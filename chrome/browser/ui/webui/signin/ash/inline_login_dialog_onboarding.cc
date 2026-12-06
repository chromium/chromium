// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/ash/inline_login_dialog_onboarding.h"

#include <utility>

#include "base/check.h"
#include "components/account_manager_core/account_manager_metrics.h"
#include "components/user_manager/user_manager.h"
#include "ui/aura/window.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/widget/widget.h"

namespace ash {

InlineLoginDialogOnboarding::Delegate::Delegate(
    InlineLoginDialogOnboarding* dialog)
    : dialog_(dialog) {
  CHECK(dialog_);
  CHECK(!dialog_->delegate_);

  dialog_->delegate_ = this;
}

InlineLoginDialogOnboarding::Delegate::~Delegate() {
  CloseWithoutCallback();
}

void InlineLoginDialogOnboarding::Delegate::CloseWithoutCallback() {
  if (!dialog_) {
    return;
  }

  dialog_->dialog_closed_callback_.Reset();
  Close();
}

void InlineLoginDialogOnboarding::Delegate::Close() {
  if (!dialog_) {
    return;
  }

  // Closing is asynchronous, so detach now to prevent interacting with or
  // closing the dialog a second time while it is going away.
  InlineLoginDialogOnboarding* dialog = std::exchange(dialog_, nullptr);
  dialog->delegate_ = nullptr;
  dialog->Close();
}

void InlineLoginDialogOnboarding::Delegate::UpdateDialogBounds(
    const gfx::Rect& new_bounds) {
  if (dialog_) {
    dialog_->UpdateDialogBounds(new_bounds);
  }
}

void InlineLoginDialogOnboarding::Delegate::OnDialogClosing(
    base::PassKey<InlineLoginDialogOnboarding>) {
  dialog_ = nullptr;
}

// static
InlineLoginDialogOnboarding* InlineLoginDialogOnboarding::Show(
    const gfx::Size& size,
    gfx::NativeWindow window,
    base::OnceClosure dialog_closed_callback) {
  CHECK(user_manager::UserManager::Get()->IsLoggedInAsChildUser(),
        base::NotFatalUntil::M162);

  account_manager::RecordAccountAdditionSource(
      account_manager::AccountAdditionSource::kOnboarding);

  CHECK(window, base::NotFatalUntil::M162);

  auto* dialog =
      new InlineLoginDialogOnboarding(size, std::move(dialog_closed_callback));
  dialog->ShowSystemDialog(window);
  dialog->AttachWidgetObserver();

  return dialog;
}

ui::mojom::ModalType InlineLoginDialogOnboarding::GetDialogModalType() const {
  // Override the default system-modal behavior of the dialog so that the
  // shelf can be accessed during onboarding.
  return ui::mojom::ModalType::kWindow;
}

InlineLoginDialogOnboarding::InlineLoginDialogOnboarding(
    const gfx::Size& size,
    base::OnceClosure dialog_closed_callback)
    : size_(size), dialog_closed_callback_(std::move(dialog_closed_callback)) {
  set_dialog_modal_type(ui::mojom::ModalType::kChild);
}

InlineLoginDialogOnboarding::~InlineLoginDialogOnboarding() {
  DetachDelegate();
}

void InlineLoginDialogOnboarding::UpdateDialogBounds(const gfx::Rect& bounds) {
  size_ = bounds.size();
  dialog_window()->SetBounds(bounds);
}

void InlineLoginDialogOnboarding::GetDialogSize(gfx::Size* size) const {
  *size = size_;
}

void InlineLoginDialogOnboarding::AdjustWidgetInitParams(
    views::Widget::InitParams* params) {
  InlineLoginDialog::AdjustWidgetInitParams(params);
  params->type = views::Widget::InitParams::Type::TYPE_WINDOW_FRAMELESS;
}

void InlineLoginDialogOnboarding::OnDialogClosed(
    const std::string& json_retval) {
  // Detach before running the callback because `this` is deleted at the end of
  // this call chain, and the callback may destroy the `Delegate`.
  DetachDelegate();

  if (dialog_closed_callback_) {
    std::move(dialog_closed_callback_).Run();
  }

  InlineLoginDialog::OnDialogClosed(json_retval);
}

void InlineLoginDialogOnboarding::DetachDelegate() {
  if (delegate_) {
    std::exchange(delegate_, nullptr)
        ->OnDialogClosing(base::PassKey<InlineLoginDialogOnboarding>());
  }
}

}  // namespace ash
