// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/cred_man_controller.h"

#include "base/android/device_info.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/content/browser/keyboard_replacing_surface_visibility_controller.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_credential_filler.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"

namespace password_manager {

namespace {

bool IsReauthBeforeFillingRequired(
    PasswordManagerClient* client,
    device_reauth::DeviceAuthenticator* authenticator) {
  if (!base::FeatureList::IsEnabled(features::kDeviceReauthRefactor)) {
    return client->IsReauthBeforeFillingRequiredLegacy(authenticator);
  }
  return client->IsReauthBeforeFillingRequired(
      client->GetDeviceAuthAvailabilityChecker().get());
}

}  // namespace

using webauthn::WebAuthnCredManDelegate;

CredManController::CredManController(
    base::WeakPtr<KeyboardReplacingSurfaceVisibilityController>
        visibility_controller,
    password_manager::PasswordManagerClient* password_client)
    : visibility_controller_(visibility_controller),
      password_client_(password_client),
      authenticator_(password_client->GetDeviceAuthenticator()) {}

CredManController::~CredManController() {
  // Invalidate weak pointers before canceling because `Cancel()` may
  // synchronously invoke the authentication callback.
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (visibility_controller_) {
    visibility_controller_->Reset();
  }
  if (authenticator_) {
    authenticator_->Cancel();
  }
}

bool CredManController::Show(
    raw_ptr<WebAuthnCredManDelegate> cred_man_delegate,
    std::unique_ptr<PasswordCredentialFiller> filler,
    base::WeakPtr<password_manager::ContentPasswordManagerDriver> frame_driver,
    bool is_webauthn_form,
    PasskeyDelayCallback delay_callback) {
  // webauthn forms without passkeys should show TouchToFill bottom sheet.
  if (!cred_man_delegate || !is_webauthn_form ||
      WebAuthnCredManDelegate::CredManMode() !=
          WebAuthnCredManDelegate::CredManEnabledMode::kAllCredMan) {
    return false;
  }

  switch (cred_man_delegate->HasPasskeys()) {
    case WebAuthnCredManDelegate::State::kHasPasskeys:
      break;
    case WebAuthnCredManDelegate::State::kNotReady:
      if (!delay_callback.is_null()) {
        base::OnceCallback<void(base::OnceClosure)> notification_callback =
            base::BindOnce(&WebAuthnCredManDelegate::
                               RequestNotificationWhenCredentialsReady,
                           cred_man_delegate->AsWeakPtr());
        std::move(delay_callback).Run(std::move(notification_callback));
        return true;
      }
      return false;
    case WebAuthnCredManDelegate::State::kNoPasskeys:
      return false;
  }

  visibility_controller_->SetVisible(std::move(frame_driver));
  filler_ = std::move(filler);
  cred_man_delegate->SetRequestCompletionCallback(base::BindRepeating(
      &CredManController::Dismiss, weak_ptr_factory_.GetWeakPtr()));
  cred_man_delegate->SetFillingCallback(base::BindOnce(
      &CredManController::TriggerFilling, weak_ptr_factory_.GetWeakPtr()));
  cred_man_delegate->TriggerCredManUi(
      WebAuthnCredManDelegate::RequestPasswords(true));
  return true;
}

void CredManController::Dismiss(bool success) {
  if (visibility_controller_) {
    visibility_controller_->SetShown();
  }
}

void CredManController::TriggerFilling(const std::u16string& username,
                                       const std::u16string& password) {
  if (!filler_ || !visibility_controller_) {
    return;
  }
  visibility_controller_->SetShown();

  if (!base::FeatureList::IsEnabled(features::kSkipChromeReauthForCredMan)) {
    if (!IsReauthBeforeFillingRequired(password_client_,
                                       authenticator_.get())) {
      FillUsernameAndPassword(username, password);
      return;
    }
    CHECK(authenticator_);
    authenticator_->AuthenticateWithMessage(
        u"",
        base::BindOnce(&CredManController::OnReauthCompleted,
                       weak_ptr_factory_.GetWeakPtr(), username, password));
    return;
  }
  // CredMan re-authenticates the user based on the "re-auth before filling"
  // setting, so re-authenticating in Chrome too would prompt the user twice.
  // That setting doesn't exist on automotive, where re-auth is always required,
  // so Chrome still re-authenticates there.
  if (base::android::device_info::is_automotive() &&
      IsReauthBeforeFillingRequired(password_client_, authenticator_.get())) {
    CHECK(authenticator_);
    authenticator_->AuthenticateWithMessage(
        u"",
        base::BindOnce(&CredManController::OnReauthCompleted,
                       weak_ptr_factory_.GetWeakPtr(), username, password));
  } else {
    FillUsernameAndPassword(username, password);
  }
}

void CredManController::FillUsernameAndPassword(
    const std::u16string& username,
    const std::u16string& password) {
  filler_->FillUsernameAndPassword(
      username, password,
      base::BindOnce(base::BindOnce([](bool triggered_submission) {
        base::UmaHistogramBoolean(
            "PasswordManager.CredMan.PasswordFormSubmissionTriggered",
            triggered_submission);
      })));
}

void CredManController::OnReauthCompleted(const std::u16string& username,
                                          const std::u16string& password,
                                          bool auth_successful) {
  if (!auth_successful) {
    return;
  }
  FillUsernameAndPassword(username, password);
}

}  // namespace password_manager
