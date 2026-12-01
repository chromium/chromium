// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "content/shell/browser/shell_javascript_dialog.h"
#include "content/shell/browser/shell_javascript_dialog_manager.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/views/controls/message_box_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace content {

using views::DialogDelegate;
using views::MessageBoxView;
using views::Widget;

namespace {

std::unique_ptr<MessageBoxView> CreateMessageBoxView(
    JavaScriptDialogType dialog_type,
    const std::u16string& message_text,
    const std::u16string& default_prompt_text) {
  auto message_box_view = std::make_unique<MessageBoxView>(
      message_text, /*detect_directionality=*/true);
  if (dialog_type == JAVASCRIPT_DIALOG_TYPE_PROMPT) {
    message_box_view->SetPromptField(default_prompt_text);
  }
  return message_box_view;
}

std::unique_ptr<DialogDelegate> CreateDialogDelegate(
    JavaScriptDialogType dialog_type,
    std::unique_ptr<MessageBoxView> message_box_view,
    base::OnceClosure accept_callback,
    base::OnceClosure cancel_callback) {
  auto delegate = std::make_unique<DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetTitle(u"JavaScript alert");
  delegate->SetModalType(ui::mojom::ModalType::kWindow);
  delegate->SetShowCloseButton(false);
  // DialogDelegate shows both OK and Cancel by default.
  if (dialog_type == JAVASCRIPT_DIALOG_TYPE_ALERT) {
    delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk));
  }
  delegate->SetAcceptCallback(std::move(accept_callback));
  delegate->SetCancelCallback(std::move(cancel_callback));
  if (message_box_view->GetVisiblePromptField()) {
    delegate->SetInitiallyFocusedView(
        message_box_view->GetVisiblePromptField());
  }
  delegate->SetContentsView(std::move(message_box_view));
  return delegate;
}

}  // namespace

ShellJavaScriptDialog::ShellJavaScriptDialog(
    ShellJavaScriptDialogManager* manager,
    gfx::NativeWindow parent_window,
    JavaScriptDialogType dialog_type,
    const std::u16string& message_text,
    const std::u16string& default_prompt_text,
    JavaScriptDialogManager::DialogClosedCallback callback)
    : callback_(std::move(callback)), manager_(manager) {
  auto message_box_view =
      CreateMessageBoxView(dialog_type, message_text, default_prompt_text);
  // `this` owns `delegate_`, which holds the callbacks, and `widget_`, whose
  // view tree holds the message box, so the callbacks cannot outlive either.
  base::OnceClosure accept_callback = base::BindOnce(
      [](ShellJavaScriptDialog* dialog, MessageBoxView* message_box) {
        dialog->OnDialogResult(/*success=*/true,
                               std::u16string(message_box->GetInputText()));
      },
      base::Unretained(this), base::Unretained(message_box_view.get()));
  base::OnceClosure cancel_callback = base::BindOnce(
      &ShellJavaScriptDialog::OnDialogResult, base::Unretained(this),
      /*success=*/false, std::u16string());
  delegate_ = CreateDialogDelegate(dialog_type, std::move(message_box_view),
                                   std::move(accept_callback),
                                   std::move(cancel_callback));

  widget_ = base::WrapUnique(DialogDelegate::CreateDialogWidget(
      delegate_.get(), /*context=*/gfx::NativeWindow(),
      /*parent=*/parent_window));
  // Route every close request (OK, Cancel, Esc, or the window manager) through
  // the manager, which destroys `this` and with it `widget_`.
  widget_->MakeCloseSynchronous(
      base::BindOnce([](ShellJavaScriptDialog* dialog,
                        Widget::ClosedReason) { dialog->OnWidgetClosing(); },
                     base::Unretained(this)));
  widget_->Show();
}

ShellJavaScriptDialog::~ShellJavaScriptDialog() = default;

void ShellJavaScriptDialog::Cancel() {
  if (callback_) {
    std::move(callback_).Run(false, std::u16string());
  }
}

void ShellJavaScriptDialog::OnDialogResult(bool success,
                                           std::u16string user_input) {
  success_ = success;
  user_input_ = std::move(user_input);
}

void ShellJavaScriptDialog::OnWidgetClosing() {
  // Run the callback last, after `this` is gone, in case it tears down the
  // manager.
  JavaScriptDialogManager::DialogClosedCallback callback = std::move(callback_);
  bool success = success_;
  std::u16string user_input = std::move(user_input_);
  // Deletes `this`.
  manager_->DialogClosed(this);
  if (callback) {
    std::move(callback).Run(success, user_input);
  }
}

}  // namespace content
