// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/widget/widget.h"

DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubblePrimaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleSecondaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleActionButtonElementId);

namespace {

constexpr int kBubbleWidth = 392;

int GetConfirmationAvatarPillMessageId(
    switches::AccountPreviewSwitchingAccountDesktopArm arm) {
  switch (arm) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      return IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      return IDS_AVATAR_BUTTON_PROFILE_CREATED;
  }
}

class AccountSwitchingConfirmationBubbleDelegate
    : public ui::DialogModelDelegate,
      public signin::IdentityManager::Observer {
 public:
  AccountSwitchingConfirmationBubbleDelegate(
      signin::IdentityManager& identity_manager,
      AvatarToolbarButtonInterface& avatar_button,
      switches::AccountPreviewSwitchingAccountDesktopArm arm,
      CoreAccountId account_id,
      base::ScopedClosureRunner keep_visible)
      : account_id_(std::move(account_id)),
        keep_visible_(std::move(keep_visible)) {
    // Do not set `should_announce`: the anchored confirmation dialog itself
    // takes focus and is announced by screen readers on open. Passing
    // `std::nullopt` for `accessibility_label` sets the accessible name to the
    // pill text ("Account changed" or "Profile created") and preserves the
    // profile/account tooltip as the accessible description.
    clear_avatar_button_effects_ = avatar_button.SetExplicitButtonState(
        l10n_util::GetStringUTF16(GetConfirmationAvatarPillMessageId(arm)),
        /*accessibility_label=*/std::nullopt,
        base::IgnoreArgs<bool>(base::BindRepeating(
            &AccountSwitchingConfirmationBubbleDelegate::OnPillPressed,
            weak_ptr_factory_.GetWeakPtr())),
        /*should_announce=*/false);
    identity_manager_observation_.Observe(&identity_manager);
  }

  ~AccountSwitchingConfirmationBubbleDelegate() override { ReleaseAllState(); }

  void OnPillPressed() { CloseWidget(); }

  void OnWidgetClosed() { ReleaseAllState(); }

  void OnDialogDestroying() { ReleaseAllState(); }

  base::WeakPtr<AccountSwitchingConfirmationBubbleDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
            signin::PrimaryAccountChangeEvent::Type::kNone &&
        event_details.GetCurrentState().primary_account.account_id !=
            account_id_) {
      CloseWidget();
    }
  }

  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    if (account_id == account_id_) {
      CloseWidget();
    }
  }

  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override {
    if (error.IsPersistentError() && account_info.account_id == account_id_) {
      CloseWidget();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

 private:
  void ReleaseAllState() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    keep_visible_.RunAndReset();
  }

  void CloseWidget() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (!dialog_model() || !dialog_model()->host()) {
      return;
    }
    auto* host =
        static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
    if (views::Widget* widget = host->GetWidget();
        widget && !widget->IsClosed()) {
      // Close via `Widget::CloseWithReason()` rather than
      // `dialog_model()->host()->Close()` because
      // `BubbleDialogModelHost::Close()` resets `model_` synchronously while
      // `MakeCloseSynchronous` + `DeleteSoon` keeps the widget alive until the
      // next task (see crbug.com/595494246).
      widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    }
  }

  const CoreAccountId account_id_;
  base::ScopedClosureRunner keep_visible_;
  base::ScopedClosureRunner clear_avatar_button_effects_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::WeakPtrFactory<AccountSwitchingConfirmationBubbleDelegate>
      weak_ptr_factory_{this};
};

// Free helper bound to `MakeCloseSynchronous` so `on_close` still runs if
// `Widget::CloseNow()` or direct native destruction destroys the delegate
// before invoking the synchronous close callback.
void OnConfirmationBubbleWidgetClosed(
    base::WeakPtr<AccountSwitchingConfirmationBubbleDelegate> delegate,
    views::Widget::ClosedCallback on_close,
    views::Widget::ClosedReason reason) {
  if (delegate) {
    delegate->OnWidgetClosed();
  }
  if (on_close) {
    std::move(on_close).Run(reason);
  }
}

}  // namespace

std::unique_ptr<views::Widget> CreateAccountSwitchingConfirmationBubble(
    signin::IdentityManager& identity_manager,
    AvatarToolbarButtonInterface& avatar_button,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible,
    const CoreAccountInfo& account,
    views::Widget::ClosedCallback on_close) {
  CHECK(!anchor.IsNull());
  CHECK(!account.IsEmpty());
  CHECK(!account.email.empty());

  const switches::AccountPreviewSwitchingAccountDesktopArm arm =
      switches::kAccountPreviewSwitchingAccountDesktopArm.Get();

  auto model_delegate =
      std::make_unique<AccountSwitchingConfirmationBubbleDelegate>(
          identity_manager, avatar_button, arm, account.account_id,
          std::move(keep_visible));
  auto* model_delegate_ptr = model_delegate.get();

  const std::u16string account_email = base::UTF8ToUTF16(account.email);

  ui::DialogModel::Builder dialog_model_builder(std::move(model_delegate));
  dialog_model_builder
      .SetInternalName("AccountSwitchingConfirmationBubbleViews")
      .OverrideShowCloseButton(true)
      .DisableCloseOnDeactivate()
      .SetDialogDestroyingCallback(base::BindOnce(
          &AccountSwitchingConfirmationBubbleDelegate::OnDialogDestroying,
          base::Unretained(model_delegate_ptr)));

  switch (arm) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      dialog_model_builder
          .SetTitle(l10n_util::GetStringFUTF16(
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_TITLE,
              account_email))
          .AddParagraph(
              ui::DialogModelLabel(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_BODY)
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubblePrimaryBodyElementId)
          .AddParagraph(
              ui::DialogModelLabel(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_RELOAD_NOTICE)
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubbleSecondaryBodyElementId);
      break;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      dialog_model_builder
          .SetTitle(l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_TITLE))
          .AddParagraph(
              ui::DialogModelLabel(
                  l10n_util::GetStringFUTF16(
                      IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_BODY,
                      account_email))
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubblePrimaryBodyElementId);
      break;
  }

  dialog_model_builder.AddOkButton(
      base::DoNothing(),
      ui::DialogModel::Button::Params()
          .SetLabel(l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_GOT_IT_BUTTON))
          .SetId(kAccountSwitchingConfirmationBubbleActionButtonElementId));

  auto bubble_delegate = std::make_unique<views::BubbleDialogModelHost>(
      dialog_model_builder.Build(), anchor, views::BubbleBorder::TOP_RIGHT);
  bubble_delegate->set_fixed_width(kBubbleWidth);
  return views::BubbleDialogDelegate::CreateBubble(
      bubble_delegate.release(),
      base::BindOnce(&OnConfirmationBubbleWidgetClosed,
                     model_delegate_ptr->GetWeakPtr(), std::move(on_close)));
}
