// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AUTOFILL_POPUP_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_VIEW_IMPL_H_
#define CHROME_BROWSER_UI_VIEWS_AUTOFILL_POPUP_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_VIEW_IMPL_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_view.h"
#include "chrome/browser/ui/views/autofill/popup/popup_base_view.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/md_text_button_with_spinner.h"
#include "ui/views/input_event_activation_protector.h"
#include "url/origin.h"

namespace gfx {
class Image;
}

namespace ui {
class Accelerator;
class Event;
}

namespace views {
class Widget;
class ImageView;
class MdTextButton;
class StyledLabel;
class Throbber;
}  // namespace views

namespace autofill {

class EmailVerificationPopupController;

// The Views implementation of `EmailVerificationPopupView`.
class EmailVerificationPopupViewImpl : public EmailVerificationPopupView,
                                       public PopupBaseView {
  METADATA_HEADER(EmailVerificationPopupViewImpl, PopupBaseView)
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kElementId);

  enum class PopupViewId {
    kNone = 0,
    kConfirmButton,
    kCancelButton,
  };

  static base::WeakPtr<EmailVerificationPopupViewImpl> Show(
      base::WeakPtr<EmailVerificationPopupController> controller,
      views::Widget* parent_widget,
      const url::Origin& issuer_origin,
      const gfx::Image& issuer_logo,
      const std::u16string& email,
      base::OnceCallback<void(bool)> callback,
      base::RepeatingClosure on_settings_link_clicked);

  EmailVerificationPopupViewImpl(
      base::WeakPtr<EmailVerificationPopupController> controller,
      views::Widget* parent_widget,
      const url::Origin& issuer_origin,
      const gfx::Image& issuer_logo,
      const std::u16string& email,
      base::OnceCallback<void(bool)> callback,
      base::RepeatingClosure on_settings_link_clicked);
  EmailVerificationPopupViewImpl(const EmailVerificationPopupViewImpl&) =
      delete;
  EmailVerificationPopupViewImpl& operator=(
      const EmailVerificationPopupViewImpl&) = delete;

  ~EmailVerificationPopupViewImpl() override;

  // EmailVerificationPopupView:
  void Hide() override;
  void ShowLoadingState() override;
  bool OverlapsWithPictureInPictureWindow() const override;
  bool IsActive() const override;

  // PopupBaseView:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;

  // views::WidgetDelegate:
  views::View* GetInitiallyFocusedView() override;

  views::Throbber* throbber_for_testing();
  views::ImageView* icon_view_for_testing() { return icon_view_; }
  views::StyledLabel* description_label_for_testing() {
    return description_label_;
  }
  views::MdTextButton* confirm_button_for_testing() { return confirm_button_; }
  views::MdTextButton* cancel_button_for_testing() { return cancel_button_; }

 private:
  bool Show();
  void OnConfirm(const ui::Event& event);
  void OnCancel(const ui::Event& event);
  void OnSettingsLinkClicked(const ui::Event& event);

  base::OnceCallback<void(bool)> callback_;
  base::RepeatingClosure on_settings_link_clicked_;
  views::InputEventActivationProtector input_protector_;
  raw_ptr<views::ImageView> icon_view_ = nullptr;
  raw_ptr<views::StyledLabel> description_label_ = nullptr;
  raw_ptr<views::MdTextButtonWithSpinner> confirm_button_ = nullptr;
  raw_ptr<views::MdTextButton> cancel_button_ = nullptr;
  base::WeakPtrFactory<EmailVerificationPopupViewImpl> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_VIEWS_AUTOFILL_POPUP_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_VIEW_IMPL_H_
