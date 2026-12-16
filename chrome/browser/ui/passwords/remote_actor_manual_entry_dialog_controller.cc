// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/views/passwords/remote_actor_manual_entry_dialog_view.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/web_contents.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace password_manager {

RemoteActorManualEntryDialogResult::RemoteActorManualEntryDialogResult() =
    default;
RemoteActorManualEntryDialogResult::RemoteActorManualEntryDialogResult(
    RemoteActorManualEntryDialogResult&&) noexcept = default;
RemoteActorManualEntryDialogResult&
RemoteActorManualEntryDialogResult::operator=(
    RemoteActorManualEntryDialogResult&&) noexcept = default;
RemoteActorManualEntryDialogResult::~RemoteActorManualEntryDialogResult() =
    default;

RemoteActorManualEntryDialogController::RemoteActorManualEntryDialogController(
    content::WebContents* web_contents,
    url::Origin target_origin,
    std::optional<bool> default_save_to_gpm,
    OnResultCallback callback)
    : web_contents_(web_contents ? web_contents->GetWeakPtr() : nullptr),
      target_origin_(std::move(target_origin)),
      default_save_to_gpm_(default_save_to_gpm),
      callback_(std::move(callback)) {
  CHECK(!target_origin_.opaque());
  CHECK_EQ(target_origin_.scheme(), url::kHttpsScheme);
}

RemoteActorManualEntryDialogController::
    ~RemoteActorManualEntryDialogController() {
  if (view_) {
    view_->DetachController();
    view_.reset();
  }
  Complete(
      base::unexpected(RemoteActorManualEntryDialogDismissReason::kCancelled));
}

void RemoteActorManualEntryDialogController::Show() {
  CHECK(!std::exchange(show_called_, true));
  if (!web_contents_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &RemoteActorManualEntryDialogController::Complete,
            weak_ptr_factory_.GetWeakPtr(),
            base::unexpected(
                RemoteActorManualEntryDialogDismissReason::kFailedToShow)));
    return;
  }

  std::u16string account_email;
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents_->GetBrowserContext())) {
    if (signin::IdentityManager* identity_manager =
            IdentityManagerFactory::GetForProfile(profile)) {
      const CoreAccountInfo primary_account =
          identity_manager->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin);
      if (identity_manager->FindExtendedAccountInfo(primary_account)
              .CanHaveEmailAddressDisplayed()) {
        account_email = base::UTF8ToUTF16(primary_account.email);
      }
    }
  }

  RemoteActorManualEntryDialogView::Params params;
  params.target_origin = target_origin_;
  params.account_email = std::move(account_email);
  params.default_save_to_gpm = default_save_to_gpm_;
  base::WeakPtr<RemoteActorManualEntryDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  std::unique_ptr<RemoteActorManualEntryDialogView> view =
      RemoteActorManualEntryDialogView::Show(
          web_contents_.get(), std::move(params),
          base::BindOnce(
              &RemoteActorManualEntryDialogController::OnDialogResult,
              weak_this));
  if (!weak_this) {
    return;
  }
  view_ = std::move(view);
  if (!view_ && callback_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &RemoteActorManualEntryDialogController::Complete, weak_this,
            base::unexpected(
                RemoteActorManualEntryDialogDismissReason::kFailedToShow)));
  }
}

void RemoteActorManualEntryDialogController::OnDialogResult(
    DialogOutcome result) {
  // The widget has already been synchronously destroyed by
  // `MakeCloseSynchronous()`.
  view_.reset();
  Complete(std::move(result));
}

void RemoteActorManualEntryDialogController::Complete(DialogOutcome result) {
  if (callback_) {
    std::move(callback_).Run(std::move(result));
  }
}

}  // namespace password_manager
