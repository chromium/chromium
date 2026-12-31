// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_utils.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_ui_utils.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/origin.h"

namespace actor_login {

const password_manager::StoredCredential* FindMatchingStoredCredential(
    base::span<const password_manager::StoredCredential> matches,
    const Credential& credential) {
  for (const password_manager::StoredCredential& stored_credential : matches) {
    // Don't consider weakly affiliated credentials (grouped) because they are
    // not provided in the "Get" step and thus don't actually match the
    // credential that was selected for filling.
    if (password_manager_util::GetMatchType(stored_credential) ==
        password_manager_util::GetLoginMatchType::kGrouped) {
      continue;
    }

    // PSL matches are never assigned persistent permission during discovery.
    // If we are attempting to use a persistent permission, the intended target
    // was an exact or affiliated match. We must not allow falling back to a
    // PSL match.
    if (credential.has_persistent_permission &&
        password_manager_util::GetMatchType(stored_credential) ==
            password_manager_util::GetLoginMatchType::kPSL) {
      continue;
    }

    if (stored_credential.username_value == credential.username &&
        stored_credential.signon_realm == credential.signon_realm) {
      return &stored_credential;
    }
  }
  return nullptr;
}

std::unique_ptr<password_manager::FormFetcher> CreateFormFetcherForOrigin(
    const url::Origin& origin,
    password_manager::PasswordManagerClient* client) {
  password_manager::PasswordFormDigest form_digest(
      password_manager::PasswordForm::Scheme::kHtml,
      password_manager_util::GetSignonRealm(origin.GetURL()), origin.GetURL());
  return std::make_unique<password_manager::FormFetcherImpl>(
      std::move(form_digest), client,
      /*should_migrate_http_passwords=*/false);
}

ActorLoginDeviceReauthenticator::ActorLoginDeviceReauthenticator(
    password_manager::PasswordManagerClient* client)
    : client_(CHECK_DEREF(client)) {}

ActorLoginDeviceReauthenticator::~ActorLoginDeviceReauthenticator() = default;

bool ActorLoginDeviceReauthenticator::IsReauthRequired() {
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    device_authenticator_ = client_->GetDeviceAuthenticator();
    return client_->IsReauthBeforeFillingRequiredLegacy(
        device_authenticator_.get());
  }
  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
      client_->GetDeviceAuthAvailabilityChecker();
  return client_->IsReauthBeforeFillingRequired(checker.get());
}

void ActorLoginDeviceReauthenticator::Authenticate(
    const url::Origin& origin,
    base::OnceCallback<void(bool authenticated)> callback) {
  if (base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    device_authenticator_ = client_->GetDeviceAuthenticator();
  }
  CHECK(device_authenticator_);

  std::u16string message;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_IOS)
  const std::u16string shown_origin =
      base::UTF8ToUTF16(password_manager::GetShownOrigin(origin));
  message = l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH,
                                       shown_origin);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_IOS)

  device_authenticator_->AuthenticateWithMessage(
      message, password_manager::metrics_util::TimeCallbackMediumTimes(
                   std::move(callback),
                   "PasswordManager.ActorLogin.AuthenticationTime2"));
}

void ActorLoginDeviceReauthenticator::Cancel() {
  device_authenticator_.reset();
}

}  // namespace actor_login
