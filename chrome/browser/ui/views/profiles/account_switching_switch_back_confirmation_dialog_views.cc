// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/account_switching_switch_back_confirmation_dialog.h"
#include "chrome/browser/ui/signin/signin_modal_dialog.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_device_info/device_info.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogSecondaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId);

namespace {

class AccountSwitchingSwitchBackConfirmationDialog
    : public SigninModalDialog,
      public signin::IdentityManager::Observer,
      public views::WidgetObserver {
 public:
  AccountSwitchingSwitchBackConfirmationDialog(
      signin::IdentityManager& identity_manager,
      CoreAccountId current_account_id,
      CoreAccountId target_account_id,
      base::OnceClosure on_confirm,
      base::OnceClosure on_close)
      : SigninModalDialog(std::move(on_close)),
        current_account_id_(std::move(current_account_id)),
        target_account_id_(std::move(target_account_id)),
        on_confirm_(std::move(on_confirm)) {
    identity_manager_observation_.Observe(&identity_manager);
  }

  AccountSwitchingSwitchBackConfirmationDialog(
      const AccountSwitchingSwitchBackConfirmationDialog&) = delete;
  AccountSwitchingSwitchBackConfirmationDialog& operator=(
      const AccountSwitchingSwitchBackConfirmationDialog&) = delete;

  ~AccountSwitchingSwitchBackConfirmationDialog() override {
    RecordOutcomeOnce(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::kIgnored);
  }

  void Show(
      BrowserWindowInterface& browser,
      const CoreAccountInfo& current_account,
      const CoreAccountInfo& target_account,
      std::optional<syncer::DeviceInfo::FormFactor> remote_device_form_factor) {
    const std::u16string target_email = base::UTF8ToUTF16(target_account.email);

    ui::DialogModel::Builder dialog_builder;
    dialog_builder
        .SetInternalName("AccountSwitchingSwitchBackConfirmationDialogViews")
        .OverrideShowCloseButton(false)
        .SetTitle(l10n_util::GetStringFUTF16(
            IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_TITLE,
            target_email))
        .AddParagraph(
            ui::DialogModelLabel(
                signin::GetAccountSwitchingSwitchBackConfirmationDialogBody(
                    current_account.email, remote_device_form_factor))
                .set_is_secondary()
                .set_allow_character_break(),
            /*header=*/std::u16string(),
            kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId)
        .AddParagraph(
            ui::DialogModelLabel(
                IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_SECONDARY_BODY)
                .set_is_secondary(),
            /*header=*/std::u16string(),
            kAccountSwitchingSwitchBackConfirmationDialogSecondaryBodyElementId)
        .AddCancelButton(
            base::DoNothing(),
            ui::DialogModel::Button::Params()
                .SetLabel(l10n_util::GetStringUTF16(IDS_CANCEL))
                .SetStyle(ui::ButtonStyle::kTonal)
                .SetId(
                    kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId))
        .AddOkButton(
            base::BindOnce(
                &AccountSwitchingSwitchBackConfirmationDialog::OnConfirmClicked,
                weak_ptr_factory_.GetWeakPtr()),
            ui::DialogModel::Button::Params()
                .SetLabel(l10n_util::GetStringUTF16(
                    IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_CONFIRM_BUTTON))
                .SetStyle(ui::ButtonStyle::kProminent)
                .SetId(
                    kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId));

    widget_ = chrome::ShowBrowserModal(&browser, dialog_builder.Build());
    CHECK(widget_);
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::kShown);
    if (auto* bubble_delegate =
            widget_->widget_delegate()->AsBubbleDialogDelegate()) {
      // `BubbleDialogModelHost` does not forward
      // `DialogModelLabel::allow_character_break()` to `views::Label`, so set
      // it directly on the body paragraph containing the email address.
      views::View* body_view =
          views::ElementTrackerViews::GetInstance()->GetUniqueView(
              kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId,
              views::ElementTrackerViews::GetContextForWidget(widget_));
      if (auto* body_label = views::AsViewClass<views::Label>(body_view)) {
        body_label->SetAllowCharacterBreak(true);
      }
      if (views::BubbleFrameView* frame_view =
              bubble_delegate->GetBubbleFrameView()) {
        if (auto* title_label =
                views::AsViewClass<views::Label>(frame_view->title())) {
          title_label->SetAllowCharacterBreak(true);
        }
        bubble_delegate->SizeToContents();
      }
    }
    widget_observation_.Observe(widget_);
  }

  // SigninModalDialog:
  void CloseModalDialog() override {
    RecordOutcomeOnce(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::kIgnored);
    identity_manager_observation_.Reset();
    widget_observation_.Reset();
    on_confirm_.Reset();
    if (views::Widget* widget = std::exchange(widget_, nullptr);
        widget && !widget->IsClosed()) {
      widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    }
    // Must notify synchronously because
    // `SigninViewController::CloseModalSignin` expects `dialog_` to be cleared
    // before `CloseModalDialog()` returns. Destroys `this`.
    NotifyClosedOnce();
  }

  void ResizeNativeView(int height) override {}

  content::WebContents* GetModalDialogWebContentsForTesting() override {
    return nullptr;
  }

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
            signin::PrimaryAccountChangeEvent::Type::kNone &&
        event_details.GetCurrentState().primary_account.account_id !=
            current_account_id_) {
      CloseForInvalidation();
    }
  }

  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    if (account_id == current_account_id_ || account_id == target_account_id_) {
      CloseForInvalidation();
    }
  }

  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override {
    if (error.IsPersistentError() &&
        (account_info.account_id == current_account_id_ ||
         account_info.account_id == target_account_id_)) {
      CloseForInvalidation();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

  // views::WidgetObserver:
  void OnWidgetClosing(views::Widget* widget) override {
    OnWidgetClosed(widget->closed_reason());
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    OnWidgetClosed(widget->closed_reason());
  }

 private:
  static signin::AccountSwitchingSwitchBackConfirmationDialogEvent
  GetOutcomeForClosedReason(views::Widget::ClosedReason reason) {
    using DialogEvent =
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent;
    switch (reason) {
      case views::Widget::ClosedReason::kAcceptButtonClicked:
        return DialogEvent::kConfirmed;
      case views::Widget::ClosedReason::kCancelButtonClicked:
        return DialogEvent::kCancelled;
      case views::Widget::ClosedReason::kEscKeyPressed:
        return DialogEvent::kDismissedEscapeKey;
      case views::Widget::ClosedReason::kUnspecified:
      case views::Widget::ClosedReason::kCloseButtonClicked:
      case views::Widget::ClosedReason::kLostFocus:
        return DialogEvent::kIgnored;
    }
  }

  void RecordOutcomeOnce(
      signin::AccountSwitchingSwitchBackConfirmationDialogEvent event) {
    if (outcome_recorded_) {
      return;
    }
    outcome_recorded_ = true;
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(event);
  }

  void CloseForInvalidation() {
    RecordOutcomeOnce(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::
            kClosedAccountInvalidated);
    CloseModalDialog();
  }

  void OnConfirmClicked() {
    RecordOutcomeOnce(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::kConfirmed);
    // Stop observing before running `on_confirm_`, which synchronously changes
    // the primary account and would otherwise re-entrantly close the dialog.
    identity_manager_observation_.Reset();
    if (base::OnceClosure on_confirm = std::move(on_confirm_)) {
      std::move(on_confirm).Run();
    }
  }

  void OnWidgetClosed(views::Widget::ClosedReason reason) {
    RecordOutcomeOnce(GetOutcomeForClosedReason(reason));
    identity_manager_observation_.Reset();
    widget_observation_.Reset();
    widget_ = nullptr;
    on_confirm_.Reset();
    // Destroys `this`.
    NotifyClosedOnce();
  }

  void NotifyClosedOnce() {
    if (notified_closed_) {
      return;
    }
    notified_closed_ = true;
    NotifyModalDialogClosed();
  }

  const CoreAccountId current_account_id_;
  const CoreAccountId target_account_id_;
  base::OnceClosure on_confirm_;
  raw_ptr<views::Widget> widget_ = nullptr;
  bool outcome_recorded_ = false;
  bool notified_closed_ = false;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};

  base::WeakPtrFactory<AccountSwitchingSwitchBackConfirmationDialog>
      weak_ptr_factory_{this};
};

}  // namespace

std::unique_ptr<SigninModalDialog>
CreateAccountSwitchingSwitchBackConfirmationDialog(
    BrowserWindowInterface& browser,
    signin::IdentityManager& identity_manager,
    const CoreAccountInfo& current_account,
    const CoreAccountInfo& target_account,
    std::optional<syncer::DeviceInfo::FormFactor> remote_device_form_factor,
    base::OnceClosure on_confirm,
    base::OnceClosure on_close) {
  CHECK(!current_account.IsEmpty());
  CHECK(!current_account.email.empty());
  CHECK(!target_account.IsEmpty());
  CHECK(!target_account.email.empty());
  CHECK_NE(current_account.account_id, target_account.account_id);

  auto dialog = std::make_unique<AccountSwitchingSwitchBackConfirmationDialog>(
      identity_manager, current_account.account_id, target_account.account_id,
      std::move(on_confirm), std::move(on_close));
  dialog->Show(browser, current_account, target_account,
               remote_device_form_factor);
  return dialog;
}
