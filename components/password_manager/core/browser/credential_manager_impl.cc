// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/password_manager/core/browser/credential_manager_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/utf_string_conversions.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/credential_manager_logger.h"
#include "components/password_manager/core/browser/credential_manager_pending_request_task.h"
#include "components/password_manager/core/browser/credential_manager_utils.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/form_saver.h"
#include "components/password_manager/core/browser/leak_detection/leak_detection_request_utils.h"
#include "components/password_manager/core/browser/password_feature_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_interface.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_ui_utils.h"
#include "components/password_manager/core/common/credential_manager_types.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/origin.h"

namespace password_manager {

using password_manager_util::GetLoginMatchType;
using password_manager_util::GetMatchType;

namespace {

void RunGetCallback(GetCallback callback, const CredentialInfo& info) {
  std::move(callback).Run(CredentialManagerError::SUCCESS, info);
}

}  // namespace

CredentialManagerImpl::CredentialManagerImpl(PasswordManagerClient* client)
    : client_(client), leak_delegate_(client) {}

CredentialManagerImpl::~CredentialManagerImpl() {
  CancelBiometricReauthIfOngoing();
}

void CredentialManagerImpl::Store(const CredentialInfo& credential,
                                  StoreCallback callback) {
  const url::Origin origin = GetOrigin();
  const bool was_returned_by_get =
      MatchesLastReturnedCredential(credential, origin);
  // Don't keep the returned credential in memory past a `Store()` call.
  last_returned_credential_.reset();

  if (password_manager_util::IsLoggingActive(client_)) {
    CredentialManagerLogger(client_->GetCurrentLogManager())
        .LogStoreCredential(origin, credential.type);
  }

  // Send acknowledge response back.
  std::move(callback).Run();

  if (credential.type == CredentialType::CREDENTIAL_TYPE_EMPTY ||
      !client_->IsSavingAndFillingEnabled(origin)) {
    return;
  }

  // Get the submitted form before it's erased in `NotifyStorePasswordCalled`.
  std::optional<PasswordForm> submitted_form =
      client_->GetPasswordManager()->GetSubmittedCredentials();
  last_submitted_form_ = submitted_form ? submitted_form : last_submitted_form_;
  client_->NotifyStorePasswordCalled();

  std::unique_ptr<PasswordForm> form(
      CreatePasswordFormFromCredentialInfo(credential, origin));

  // Check whether a stored password credential was leaked.
  if (credential.type == CredentialType::CREDENTIAL_TYPE_PASSWORD) {
    leak_delegate_.StartLeakCheck(LeakDetectionInitiator::kSignInCheck, *form,
                                  origin.GetURL());
  }

  std::string signon_realm = origin.GetURL().spec();
  PasswordFormDigest observed_digest(PasswordForm::Scheme::kHtml, signon_realm,
                                     origin.GetURL());

  // Create a custom form fetcher without HTTP->HTTPS migration as the API is
  // only available on HTTPS origins.
  auto form_fetcher = std::make_unique<FormFetcherImpl>(
      observed_digest, client_, /*should_migrate_http_passwords=*/false);
  form_fetcher->set_filter_grouped_credentials(false);
  form_manager_ = std::make_unique<CredentialManagerPasswordFormManager>(
      client_, std::move(form), this, /*form_saver=*/nullptr,
      std::move(form_fetcher), was_returned_by_get);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  if (!last_submitted_form_) {
    return;
  }
  bool pwm_credential_matches_cmapi_credential =
      origin.IsSameOriginWith(last_submitted_form_->url) &&
      last_submitted_form_->username_value == credential.id &&
      last_submitted_form_->password_value == credential.password;
  // Propagate the permissions set during Actor Login flow. The permission is
  // stored in `PasswordFormManager` owned by Password Manager.
  // last_submitted_form_ is saved as a member field because `Update` clears all
  // password forms tracked by Password Manager and we are not guaranteed to
  // receive a single `Update` call from a website.
  if (base::FeatureList::IsEnabled(password_manager::features::kActorLogin) &&
      last_submitted_form_->actor_login_approved &&
      pwm_credential_matches_cmapi_credential) {
    form_manager_->SetShouldStoreActorLoginPermission();
  }
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
}

void CredentialManagerImpl::PreventSilentAccess(
    PreventSilentAccessCallback callback) {
  if (password_manager_util::IsLoggingActive(client_)) {
    CredentialManagerLogger(client_->GetCurrentLogManager())
        .LogPreventSilentAccess(GetOrigin());
  }
  // Send acknowledge response back.
  std::move(callback).Run();

  PasswordStoreInterface* store = GetProfilePasswordStore();
  if (!store || !client_->IsSavingAndFillingEnabled(GetOrigin())) {
    return;
  }

  if (!pending_require_user_mediation_) {
    pending_require_user_mediation_ =
        std::make_unique<CredentialManagerPendingPreventSilentAccessTask>(this);
  }
  pending_require_user_mediation_->AddOrigin(GetSynthesizedFormForOrigin());
}

void CredentialManagerImpl::Get(CredentialMediationRequirement mediation,
                                bool include_passwords,
                                const std::vector<GURL>& federations,
                                GetCallback callback) {
  using metrics_util::LogCredentialManagerGetResult;

  PasswordStoreInterface* store = GetProfilePasswordStore();
  if (password_manager_util::IsLoggingActive(client_)) {
    CredentialManagerLogger(client_->GetCurrentLogManager())
        .LogRequestCredential(GetOrigin(), mediation, federations);
  }

  // Return an empty credential if an actor task has this tab.
  // TODO(crbug.com/568994442): On Android in 3P autofill mode,
  // ThirdPartyCredentialManagerImpl::Get() does not check HasActorTaskOnTab()
  // yet. Gate it too if Android actor tasks are in scope.
  if (client_->HasActorTaskOnTab()) {
    std::move(callback).Run(CredentialManagerError::SUCCESS, CredentialInfo());
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNone, mediation);
    return;
  }

  if (pending_request_ || !store) {
    // Callback error.
    std::move(callback).Run(
        pending_request_ ? CredentialManagerError::PENDING_REQUEST
                         : CredentialManagerError::PASSWORDSTOREUNAVAILABLE,
        std::nullopt);
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kRejected, mediation);
    return;
  }

  // Return an empty credential if the current page has TLS errors, ran
  // untrusted active content, or is being prerendered.
  if (!client_->IsFillingEnabled(GetOrigin())) {
    std::move(callback).Run(CredentialManagerError::SUCCESS, CredentialInfo());
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNone, mediation);
    return;
  }
  // Return an empty credential for incognito mode.
  if (client_->IsOffTheRecord()) {
    // Callback with empty credential info.
    std::move(callback).Run(CredentialManagerError::SUCCESS, CredentialInfo());
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNoneIncognito, mediation);
    return;
  }
  // Return an empty credential if zero-click is required but disabled.
  if (mediation == CredentialMediationRequirement::kSilent &&
      !IsZeroClickAllowed()) {
    // Callback with empty credential info.
    std::move(callback).Run(CredentialManagerError::SUCCESS, CredentialInfo());
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNoneZeroClickOff, mediation);
    return;
  }
  if (!federations.empty()) {
    metrics_util::LogCredentialManagerFederatedCredentialGet(
        metrics_util::CredentialManagerFederatedCredentialGet::kRequested);
  }
  pending_request_ = std::make_unique<CredentialManagerPendingRequestTask>(
      this, base::BindOnce(&RunGetCallback, std::move(callback)), mediation,
      include_passwords, base::ToVector(federations, &url::Origin::Create),
      GetSynthesizedFormForOrigin());
}

void CredentialManagerImpl::ResetAfterDisconnecting() {
  CancelBiometricReauthIfOngoing();
  pending_request_.reset();
  last_returned_credential_.reset();
}

bool CredentialManagerImpl::IsZeroClickAllowed() const {
  return client_->IsAutoSignInEnabled() && !client_->IsOffTheRecord();
}

PasswordFormDigest CredentialManagerImpl::GetSynthesizedFormForOrigin() const {
  PasswordFormDigest digest = {PasswordForm::Scheme::kHtml, std::string(),
                               GetOrigin().GetURL()};
  digest.signon_realm = digest.url.spec();
  return digest;
}

url::Origin CredentialManagerImpl::GetOrigin() const {
  return client_->GetLastCommittedOrigin();
}

void CredentialManagerImpl::SendCredential(SendCredentialCallback send_callback,
                                           const CredentialInfo& info) {
  if (password_manager_util::IsLoggingActive(client_)) {
    CredentialManagerLogger(client_->GetCurrentLogManager())
        .LogSendCredential(GetOrigin(), info.type);
  }
  CHECK(pending_request_);
  if (info.type != CredentialType::CREDENTIAL_TYPE_EMPTY) {
    last_returned_credential_.emplace(pending_request_->origin(), info);
  }
  std::move(send_callback).Run(info);
  pending_request_.reset();
}

void CredentialManagerImpl::SendPasswordForm(
    SendCredentialCallback send_callback,
    CredentialMediationRequirement mediation,
    const PasswordForm* form) {
  if (form && client_->IsFillingEnabled(GetOrigin()) &&
      !client_->HasActorTaskOnTab()) {
    PasswordStoreInterface* store = form->IsUsingAccountStore()
                                        ? GetAccountPasswordStore()
                                        : GetProfilePasswordStore();
    if (store) {
      // Selecting a credential in `AccountChooser` normally opts it into future
      // zero-click auto-sign-in (`skip_zero_click = false`). However,
      // `AccountChooser` does not display password-sharing sender attribution
      // or mark `sharing_notification_displayed`, so keep `skip_zero_click`
      // enabled across all store backends until the user has been notified of
      // the shared credential.
      const bool is_unnotified_shared_credential =
          form->type == PasswordForm::Type::kReceivedViaSharing &&
          !form->sharing_notification_displayed;
      if (form->skip_zero_click && !is_unnotified_shared_credential &&
          IsZeroClickAllowed()) {
        PasswordForm update_form = *form;
        update_form.skip_zero_click = false;
        store->UpdateLogin(
            password_manager::FromPasswordForm(std::move(update_form)));
      }
    }
    base::RecordAction(
        base::UserMetricsAction("CredentialManager_AccountChooser_Accepted"));
    metrics_util::LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kAccountChooser, mediation);

    bool reauth_required = false;
    if (!base::FeatureList::IsEnabled(
            password_manager::features::kDeviceReauthRefactor)) {
      std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
          client_->GetDeviceAuthenticator();
      if (authenticator &&
          client_->IsReauthBeforeFillingRequiredLegacy(authenticator.get())) {
        authenticator_ = std::move(authenticator);
        reauth_required = true;
      }
    } else {
      std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
          client_->GetDeviceAuthAvailabilityChecker();
      if (client_->IsReauthBeforeFillingRequired(checker.get())) {
        authenticator_ = client_->GetDeviceAuthenticator();
        reauth_required = true;
      }
    }

    if (reauth_required) {
      CHECK(authenticator_);
      std::u16string message;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
      const std::u16string origin = base::UTF8ToUTF16(
          password_manager::GetShownOrigin(client_->GetLastCommittedOrigin()));
      message = l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH,
                                           origin);
#endif
      auto on_reauth_completed = base::BindOnce(
          &CredentialManagerImpl::OnReauthCompleted,
          weak_ptr_factory_.GetWeakPtr(), std::move(send_callback), *form);

      authenticator_->AuthenticateWithMessage(
          message, metrics_util::TimeCallbackMediumTimes(
                       std::move(on_reauth_completed),
                       "PasswordManager.PasswordFilling.AuthenticationTime2"));
      return;
    }

    SendAccountChooserCredential(std::move(send_callback), *form);
    return;
  }

  if (!form) {
    base::RecordAction(
        base::UserMetricsAction("CredentialManager_AccountChooser_Dismissed"));
  }
  metrics_util::LogCredentialManagerGetResult(
      metrics_util::CredentialManagerGetResult::kNone, mediation);
  SendCredential(std::move(send_callback), CredentialInfo());
}

PasswordManagerClient* CredentialManagerImpl::client() const {
  return client_;
}

PasswordStoreInterface* CredentialManagerImpl::GetProfilePasswordStore() {
  return client_ ? client_->GetProfilePasswordStore() : nullptr;
}

PasswordStoreInterface* CredentialManagerImpl::GetAccountPasswordStore() {
  return client_ ? client_->GetAccountPasswordStore() : nullptr;
}

void CredentialManagerImpl::CancelBiometricReauthIfOngoing() {
  if (!authenticator_) {
    return;
  }
  authenticator_->Cancel();
  authenticator_.reset();
}

void CredentialManagerImpl::OnReauthCompleted(
    SendCredentialCallback send_callback,
    PasswordForm form,
    bool auth_succeeded) {
  authenticator_.reset();
  if (!auth_succeeded || !client_->IsFillingEnabled(GetOrigin()) ||
      client_->HasActorTaskOnTab()) {
    if (form.IsFederatedCredential()) {
      metrics_util::LogCredentialManagerFederatedCredentialGet(
          metrics_util::CredentialManagerFederatedCredentialGet::kReauthFailed);
    }
    SendCredential(std::move(send_callback), CredentialInfo());
    return;
  }
  SendAccountChooserCredential(std::move(send_callback), form);
}

void CredentialManagerImpl::SendAccountChooserCredential(
    SendCredentialCallback send_callback,
    const PasswordForm& form) {
  CredentialInfo info = PasswordFormToCredentialInfo(form);
  if (info.type == CredentialType::CREDENTIAL_TYPE_FEDERATED) {
    metrics_util::LogCredentialManagerFederatedCredentialGet(
        metrics_util::CredentialManagerFederatedCredentialGet::
            kReturnedViaAccountChooser);
  }
  SendCredential(std::move(send_callback), info);
}

void CredentialManagerImpl::DoneRequiringUserMediation() {
  DCHECK(pending_require_user_mediation_);
  pending_require_user_mediation_.reset();
}

bool CredentialManagerImpl::MatchesLastReturnedCredential(
    const CredentialInfo& credential,
    const url::Origin& origin) const {
  if (!last_returned_credential_ ||
      !last_returned_credential_->first.IsSameOriginWith(origin) ||
      last_returned_credential_->second.type != credential.type ||
      last_returned_credential_->second.id != credential.id) {
    return false;
  }
  switch (credential.type) {
    case CredentialType::CREDENTIAL_TYPE_EMPTY:
      return false;
    case CredentialType::CREDENTIAL_TYPE_PASSWORD:
      return last_returned_credential_->second.password == credential.password;
    case CredentialType::CREDENTIAL_TYPE_FEDERATED:
      return last_returned_credential_->second.federation ==
             credential.federation;
  }
}

void CredentialManagerImpl::OnProvisionalSaveComplete() {
  DCHECK(form_manager_);
  const PasswordForm& form = form_manager_->GetPendingCredentials();
  last_submitted_form_ = std::nullopt;
  // Saving can become disabled while the async store fetch is in flight (for
  // example, if the page runs untrusted active content). Note that resetting
  // `form_manager_` here synchronously destroys the calling
  // `CredentialManagerPasswordFormManager` and its owned `FormFetcherImpl`
  // inside `OnFetchCompleted()`.
  if (!client_->IsSavingAndFillingEnabled(GetOrigin(), form.url)) {
    form_manager_.reset();
    return;
  }

  if (form.federation_origin.IsValid()) {
    // If this is a federated credential, check it against the federated matches
    // produced by the PasswordFormManager. Only save silently if an exact match
    // already exists for this origin, or if `Get()` returned this credential to
    // the origin; otherwise saving a non-exact match (e.g. PSL or grouped)
    // would silently create a copy for the current origin.
    for (const password_manager::StoredCredential& match :
         form_manager_->GetFormFetcher()->GetFederatedMatches()) {
      if (match.username_value == form.username_value &&
          match.federation_origin == form.federation_origin &&
          (GetMatchType(match) == GetLoginMatchType::kExact ||
           form_manager_->was_returned_by_get())) {
        form_manager_->Save();
        return;
      }
    }
  } else if (form.match_type &&
             (!password_manager_util::IsCredentialWeakMatch(form) ||
              form_manager_->was_returned_by_get())) {
    // Otherwise, update an existing exact or affiliated password credential and
    // show an update confirmation if the password changed. Affiliated matches
    // are mutually declared and do not create a copy for the current origin.
    // This also updates the 'skip_zero_click' state, as we've gotten an
    // explicit signal that the page understands the credential management API
    // and so can be trusted to notify us when they sign the user out.
    //
    // A weak match (PSL or grouped) is only copied to the current origin
    // silently if `Get()` returned it to this origin before, e.g. after the
    // user picked it in the account chooser. Otherwise the page supplied the
    // username and password itself, and a silent copy would reveal whether its
    // guess matches a credential saved for another origin. Such credentials
    // fall through to the save prompt below.
    bool is_update_confirmation = form_manager_->IsPasswordUpdate();
    form_manager_->Save();
    if (is_update_confirmation) {
      client_->AutomaticPasswordSave(std::move(form_manager_),
                                     /*is_update_confirmation=*/true);
    }
    return;
  }

  // Otherwise, this is a new form, so ask the user if they'd like to save.
  client_->PromptUserToSaveOrUpdatePassword(std::move(form_manager_), false);
}

}  // namespace password_manager
