// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/passwords/remote_actor_selection_dialog_controller.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/schemeful_site.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "components/password_manager/core/browser/password_manager_blocklist_policy.h"
#include "components/policy/core/browser/url_list/url_blocklist_manager.h"
#endif

namespace password_manager {

namespace {

std::unique_ptr<RemoteActorSelectionDialogController> CreateDefaultDialog(
    content::WebContents* web_contents,
    std::vector<std::unique_ptr<PasswordForm>> credentials,
    const std::string& credential_domain,
    base::OnceCallback<void(std::optional<PasswordForm>)> callback) {
  return std::make_unique<RemoteActorSelectionDialogController>(
      web_contents, std::move(credentials), credential_domain,
      std::move(callback));
}

constexpr size_t kMaxArgumentLength = 256;

// Maps `RemoteActorCredentialSavingController` outcomes into the coarse-grained
// public Mojo enum so policy, incognito, conflict, and blocklist state are not
// exposed as an oracle to web content.
chrome::mojom::SaveAgentPasswordResult ToMojoSaveResult(
    RemoteActorCredentialSavingResult result,
    Profile* profile,
    std::string_view gaia_id) {
  switch (result) {
    case RemoteActorCredentialSavingResult::kSuccess:
      return chrome::mojom::SaveAgentPasswordResult::kSuccess;
    case RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid: {
      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile);
      if (!identity_manager) {
        return chrome::mojom::SaveAgentPasswordResult::kNotSignedIn;
      }
      const CoreAccountInfo primary_account =
          identity_manager->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin);
      if (primary_account.gaia.empty()) {
        return chrome::mojom::SaveAgentPasswordResult::kNotSignedIn;
      }
      if (primary_account.gaia != GaiaId(std::string(gaia_id))) {
        return chrome::mojom::SaveAgentPasswordResult::kSaveFailed;
      }
      if (identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
              primary_account.account_id)) {
        return chrome::mojom::SaveAgentPasswordResult::kNotSignedIn;
      }
      const syncer::SyncService* sync_service =
          SyncServiceFactory::GetForProfile(profile);
      if (sync_service && sync_service->GetAuthError().IsPersistentError()) {
        return chrome::mojom::SaveAgentPasswordResult::kNotSignedIn;
      }
      if (sync_service &&
          (sync_service->GetUserSettings()
               ->IsTrustedVaultKeyRequiredForPreferredDataTypes() ||
           sync_service->GetUserSettings()
               ->IsPassphraseRequiredForPreferredDataTypes())) {
        return chrome::mojom::SaveAgentPasswordResult::kVaultLocked;
      }
      return chrome::mojom::SaveAgentPasswordResult::kSaveFailed;
    }
    case RemoteActorCredentialSavingResult::kOtherError:
    case RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage:
    case RemoteActorCredentialSavingResult::kBlockedByPolicy:
    case RemoteActorCredentialSavingResult::kSharingServiceUnavailable:
    case RemoteActorCredentialSavingResult::kSharingFailed:
    case RemoteActorCredentialSavingResult::kCredentialAlreadyExists:
    case RemoteActorCredentialSavingResult::kCancelled:
      return chrome::mojom::SaveAgentPasswordResult::kSaveFailed;
  }
  NOTREACHED();
}

// Checks if the enterprise `PasswordManagerBlocklist` policy disallows saving
// credentials for `url`.
bool IsUrlDisallowedByPasswordManagerBlocklist(Profile* profile,
                                               const GURL& url) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  CHECK(profile);
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);
  if (!prefs->HasPrefPath(prefs::kPasswordManagerBlocklist)) {
    return false;
  }
  PasswordManagerBlocklistPolicy* blocklist_policy =
      PasswordManagerBlocklistPolicyFactory::GetForBrowserContext(profile);
  return blocklist_policy &&
         blocklist_policy->GetURLBlocklistState(url) ==
             policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST;
#else
  return false;
#endif
}

// Checks if enterprise policy (`GeminiSparkSettings` for `kGemini`,
// `AIModeSettings` for `kSearch`) permits remote actor credential sharing.
bool IsAllowedByPolicy(Profile* profile, RemoteActorType actor_type) {
  CHECK(profile);
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);

  switch (actor_type) {
    case RemoteActorType::kGemini: {
      // Check whether the browser, device, or account is enterprise-managed, or
      // if the preference is explicitly set by enterprise policy.
      bool is_managed =
          glic::GlicEnabling::IsBrowserManaged(profile) ||
          glic::GlicEnabling::IsDeviceManaged() ||
          glic::GlicEnabling::IsEnterpriseAccount(profile) ||
          prefs->IsManagedPreference(glic::prefs::kGlicSparkPolicySettings);

      // Apply policy if managed, unless it's a dogfood client (matching Glic
      // policy behavior).
      if (is_managed && !glic::GlicEnabling::IsLikelyDogfoodClient()) {
        auto policy_state = static_cast<glic::prefs::GlicSparkPolicyState>(
            prefs->GetInteger(glic::prefs::kGlicSparkPolicySettings));
        if (policy_state != glic::prefs::GlicSparkPolicyState::kEnabled) {
          return false;
        }
      }
      return true;
    }
    case RemoteActorType::kSearch:
      return AimEligibilityService::IsAimAllowedByPolicy(prefs);
  }
  NOTREACHED();
}

}  // namespace
DOCUMENT_USER_DATA_KEY_IMPL(RemoteActorCredentialSharingImpl);

// static
void RemoteActorCredentialSharingImpl::BindReceiver(
    mojo::PendingAssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
        receiver,
    content::RenderFrameHost* rfh) {
  if (!rfh->IsInPrimaryMainFrame()) {
    return;
  }
  if (!IsRemoteActorCredentialSharingAllowedForOrigin(
          rfh->GetLastCommittedOrigin())) {
    rfh->GetProcess()->ShutdownForBadMessage(
        content::RenderProcessHost::CrashReportMode::GENERATE_CRASH_DUMP);
    return;
  }

  auto* impl =
      RemoteActorCredentialSharingImpl::GetOrCreateForCurrentDocument(rfh);
  impl->Bind(std::move(receiver));
}

// static
RemoteActorCredentialSharingImpl::DialogFactory
RemoteActorCredentialSharingImpl::CreateDefaultFactory() {
  return base::BindRepeating(&CreateDefaultDialog);
}

RemoteActorCredentialSharingImpl::RemoteActorCredentialSharingImpl(
    content::RenderFrameHost* rfh,
    DialogFactory dialog_factory)
    : content::DocumentUserData<RemoteActorCredentialSharingImpl>(rfh),
      receiver_(this),
      dialog_factory_(std::move(dialog_factory)) {
  CHECK(dialog_factory_);
}

RemoteActorCredentialSharingImpl::~RemoteActorCredentialSharingImpl() {
  // Explicitly close the receiver before `controller_` is destroyed during
  // member destruction. Closing the binding endpoint first ensures that any
  // in-flight request callback can be safely dropped without invoking it when
  // the hosting frame is destroyed.
  receiver_.reset();
}

void RemoteActorCredentialSharingImpl::Bind(
    mojo::PendingAssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
        receiver) {
  receiver_.Bind(std::move(receiver));
}

void RemoteActorCredentialSharingImpl::RequestAgentAuthentication(
    const std::string& gaia_id,
    const std::string& domain,
    const std::string& task_id,
    chrome::mojom::RequestAgentAuthenticationOptionsPtr options,
    RequestAgentAuthenticationCallback callback) {
  if (!ValidateRequestPreconditions(gaia_id, domain, task_id)) {
    RespondWithError(std::move(callback));
    return;
  }

  const std::optional<RemoteActorType> actor_type =
      GetRemoteActorTypeForOrigin(render_frame_host().GetLastCommittedOrigin());
  if (!actor_type.has_value()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kOtherError, std::nullopt);
    RespondWithError(std::move(callback));
    return;
  }

  if (controller_ && controller_->IsActive()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kRequestAlreadyInProgress,
        *actor_type);
    RespondWithError(std::move(callback));
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());

  if (!IsAllowedByPolicy(profile, *actor_type)) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kBlockedByPolicy, *actor_type);
    RespondWithError(std::move(callback));
    return;
  }

  if (profile->IsOffTheRecord()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid,
        *actor_type);
    RespondWithError(std::move(callback));
    return;
  }

  if (!GetPasswordManagerClient()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kOtherError, *actor_type);
    RespondWithError(std::move(callback));
    return;
  }

  actor_config_ = GetRemoteActorConfig(*actor_type);

  dialog_controller_.reset();
  controller_ = std::make_unique<RemoteActorCredentialSharingController>(
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      ProfilePasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      AccountPasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      RemoteActorCredentialSharingServiceFactory::GetForProfile(profile), this);
  controller_->SetActorParameters(actor_config_->actor_type,
                                  actor_config_->oauth_client_id,
                                  actor_config_->task_namespace_id);
  controller_->SetUserHasAlreadyConsented(options &&
                                          options->user_has_already_consented);
  controller_->Start(
      gaia_id, domain, task_id,
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnShareCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void RemoteActorCredentialSharingImpl::SaveAgentPassword(
    chrome::mojom::SaveAgentPasswordOptionsPtr options,
    SaveAgentPasswordCallback callback) {
  if (!ValidateSavePreconditions(options)) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  // `ValidateSavePreconditions()` guarantees this request originated from an
  // allowlisted Gemini origin.
  constexpr RemoteActorType kActorType = RemoteActorType::kGemini;

  if (!ConsumeValidUserActivation()) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (profile->IsOffTheRecord()) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  if (!IsAllowedByPolicy(profile, kActorType)) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  if (save_controller_) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  const std::optional<url::Origin> target_origin =
      GetOriginFromDomainOrOrigin(options->domain);
  if (target_origin && IsUrlDisallowedByPasswordManagerBlocklist(
                           profile, target_origin->GetURL())) {
    RespondWithSaveResult(std::move(callback),
                          chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  RemoteActorConfig actor_config = GetRemoteActorConfig(kActorType);
  save_controller_ = std::make_unique<RemoteActorCredentialSavingController>(
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      ProfilePasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      AccountPasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      RemoteActorCredentialSharingServiceFactory::GetForProfile(profile),
      profile->GetPrefs());
  save_controller_->SetActorParameters(actor_config.actor_type,
                                       actor_config.oauth_client_id,
                                       actor_config.task_namespace_id);

  RemoteActorCredentialSavingController::NewCredentialParameters params;
  params.gaia_id = options->gaia_id;
  params.domain_or_origin = std::move(options->domain);
  params.task_id = std::move(options->task_id).value_or(std::string());
  params.username = std::move(options->username);
  params.password = PasswordString(std::move(options->password));
  params.save_to_gpm = options->save_to_gpm;
  params.save_to_passbox = options->save_to_passbox;

  save_controller_->Start(
      std::move(params),
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnSaveCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback),
                     std::move(options->gaia_id)));
}

void RemoteActorCredentialSharingImpl::RequestAgentManualAuthentication(
    chrome::mojom::RequestAgentManualAuthenticationOptionsPtr options,
    RequestAgentManualAuthenticationCallback callback) {
  if (!ValidateManualAuthenticationPreconditions(options)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            chrome::mojom::RequestAgentManualAuthenticationResult::kFailed));
    return;
  }

  // TODO(crbug.com/595928810): Implement user-activation check, dialog, and
  // credential saving/sharing flow.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          std::move(callback),
          chrome::mojom::RequestAgentManualAuthenticationResult::kFailed));
}

ChromePasswordManagerClient*
RemoteActorCredentialSharingImpl::GetPasswordManagerClient() {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  return web_contents
             ? ChromePasswordManagerClient::FromWebContents(web_contents)
             : nullptr;
}
void RemoteActorCredentialSharingImpl::ShowCredentialSelection(
    std::vector<std::unique_ptr<PasswordForm>> credentials,
    const url::Origin& origin,
    base::OnceCallback<void(CredentialOrError)> callback) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (!web_contents) {
    std::move(callback).Run(
        base::unexpected(RemoteActorCredentialSharingResult::kOtherError));
    return;
  }

  dialog_controller_ = dialog_factory_.Run(
      web_contents, std::move(credentials), origin.Serialize(),
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnDialogResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  if (actor_config_.has_value()) {
    dialog_controller_->SetActorType(actor_config_->actor_type);
    dialog_controller_->SetActorName(actor_config_->display_name);
    dialog_controller_->SetLearnMoreUrl(actor_config_->learn_more_url);
    dialog_controller_->SetActorIconUrl(actor_config_->icon_url);
  }
  dialog_controller_->Show();
}

// `RequestAgentAuthentication()` rejects requests upfront when no
// `ChromePasswordManagerClient` is attached to the `WebContents`, and as
// `WebContentsUserData` the client outlives this document-scoped object.
void RemoteActorCredentialSharingImpl::CheckIfReauthBeforeFillingRequired(
    base::OnceCallback<void(bool)> callback) {
  ChromePasswordManagerClient& client = CHECK_DEREF(GetPasswordManagerClient());
  bool reauth_required = false;
  if (!base::FeatureList::IsEnabled(features::kDeviceReauthRefactor)) {
    std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
        client.GetDeviceAuthenticator();
    reauth_required =
        authenticator &&
        client.IsReauthBeforeFillingRequiredLegacy(authenticator.get());
  } else {
    std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
        client.GetDeviceAuthAvailabilityChecker();
    reauth_required =
        checker && client.IsReauthBeforeFillingRequired(checker.get());
  }
  std::move(callback).Run(reauth_required);
}

std::unique_ptr<device_reauth::DeviceAuthenticator>
RemoteActorCredentialSharingImpl::GetDeviceAuthenticator() {
  return CHECK_DEREF(GetPasswordManagerClient()).GetDeviceAuthenticator();
}

bool RemoteActorCredentialSharingImpl::ValidateRequestPreconditions(
    const std::string& gaia_id,
    const std::string& domain,
    const std::string& task_id) {
  content::RenderFrameHost& target_frame = render_frame_host();

  if (!target_frame.IsInPrimaryMainFrame()) {
    // Only kill the renderer if the caller is genuinely a subframe or nested
    // frame; a top-level main frame can race into BFCache or pending deletion
    // while a legitimate Mojo call is in flight.
    if (target_frame.GetParentOrOuterDocument()) {
      receiver_.ReportBadMessage(
          "RemoteActorCredentialSharing: Request from subframe");
    }
    return false;
  }

  if (!HasValidUserActivation()) {
    return false;
  }

  auto* policy = content::ChildProcessSecurityPolicy::GetInstance();
  if (!policy->CanAccessDataForOrigin(
          target_frame.GetProcess()->GetID().GetUnsafeValue(),
          target_frame.GetLastCommittedOrigin())) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Process cannot access origin");
    return false;
  }

  if (gaia_id.length() >= kMaxArgumentLength ||
      domain.length() >= kMaxArgumentLength ||
      task_id.length() >= kMaxArgumentLength) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Argument length limit exceeded");
    return false;
  }

  return true;
}

bool RemoteActorCredentialSharingImpl::ValidateMainFrameAndProcessAccess(
    std::string_view subframe_bad_message) {
  content::RenderFrameHost& target_frame = render_frame_host();

  if (!target_frame.IsInPrimaryMainFrame()) {
    // Only kill the renderer if the caller is genuinely a subframe or nested
    // frame; a top-level main frame can race into BFCache or pending deletion
    // while a legitimate Mojo call is in flight.
    if (target_frame.GetParentOrOuterDocument()) {
      receiver_.ReportBadMessage(subframe_bad_message);
    }
    return false;
  }

  auto* policy = content::ChildProcessSecurityPolicy::GetInstance();
  if (!policy->CanAccessDataForOrigin(
          target_frame.GetProcess()->GetID().GetUnsafeValue(),
          target_frame.GetLastCommittedOrigin())) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Process cannot access origin");
    return false;
  }

  return true;
}

bool RemoteActorCredentialSharingImpl::ValidateSavePreconditions(
    const chrome::mojom::SaveAgentPasswordOptionsPtr& options) {
  if (!ValidateMainFrameAndProcessAccess(
          "RemoteActorCredentialSharing: Save request from subframe")) {
    return false;
  }

  if (GetRemoteActorTypeForOrigin(
          render_frame_host().GetLastCommittedOrigin()) !=
      RemoteActorType::kGemini) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Save request from non-Gemini origin");
    return false;
  }

  if (!features::RemoteActorCredentialSharingSaveNewCredentialEnabled()) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Save feature disabled");
    return false;
  }

  if (!options || !AreSaveAgentPasswordArgumentsValid(
                      options->gaia_id, options->domain, options->username,
                      options->password, options->save_to_passbox,
                      options->save_to_gpm, options->task_id)) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Invalid save arguments");
    return false;
  }

  return true;
}

bool RemoteActorCredentialSharingImpl::
    ValidateManualAuthenticationPreconditions(
        const chrome::mojom::RequestAgentManualAuthenticationOptionsPtr&
            options) {
  if (!ValidateMainFrameAndProcessAccess(
          "RemoteActorCredentialSharing: Manual authentication request from "
          "subframe")) {
    return false;
  }

  if (!GetRemoteActorTypeForOrigin(render_frame_host().GetLastCommittedOrigin())
           .has_value()) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Manual authentication request from "
        "disallowed origin");
    return false;
  }

  if (!features::RemoteActorManualAuthenticationEnabled()) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Manual authentication feature disabled");
    return false;
  }

  CHECK(options);
  if (!AreManualAuthenticationArgumentsValid(options->gaia_id, options->domain,
                                             options->task_id)) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Invalid manual authentication "
        "arguments");
    return false;
  }

  return true;
}

bool RemoteActorCredentialSharingImpl::HasValidUserActivation() {
  // Transient activation or a one-time same-site popup activation is always
  // enough. Query `kRemoteActorCredentialSharingRequireUserActivation` only as
  // a fallback so user-activated calls do not activate the field trial
  // prematurely.
  if (render_frame_host().HasTransientUserActivation() ||
      ConsumePopupUserActivation()) {
    return true;
  }
  return !features::RemoteActorCredentialSharingRequireUserActivationEnabled();
}

bool RemoteActorCredentialSharingImpl::ConsumeValidUserActivation() {
  // Consume transient activation or the one-time same-site popup fallback
  // first, querying `kRemoteActorCredentialSharingRequireUserActivation` only
  // as a fallback so user-activated calls do not activate the field trial
  // prematurely.
  if (render_frame_host().ConsumeTransientUserActivation() ||
      ConsumePopupUserActivation()) {
    return true;
  }
  return !features::RemoteActorCredentialSharingRequireUserActivationEnabled();
}

bool RemoteActorCredentialSharingImpl::ConsumePopupUserActivation() {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  bool is_new_popup =
      web_contents && web_contents->GetOriginalWindowOpenDisposition() ==
                          ::ui::mojom::WindowOpenDisposition::kNewPopup;
  content::RenderFrameHost* opener =
      web_contents ? web_contents->GetOpener() : nullptr;
  if (!opener || !is_new_popup ||
      !net::SchemefulSite::IsSameSite(
          render_frame_host().GetLastCommittedOrigin(),
          opener->GetLastCommittedOrigin())) {
    return false;
  }

  if (popup_activation_consumed_) {
    return false;
  }

  if (render_frame_host().IsLastCrossDocumentNavigationStartedByUser()) {
    popup_activation_consumed_ = true;
    return true;
  }

  return false;
}

void RemoteActorCredentialSharingImpl::OnDialogResult(
    base::OnceCallback<void(CredentialOrError)> callback,
    std::optional<PasswordForm> selected_form) {
  dialog_controller_.reset();
  if (!selected_form) {
    std::move(callback).Run(base::unexpected(
        RemoteActorCredentialSharingResult::kUserCancelledDialog));
    return;
  }
  std::move(callback).Run(std::move(*selected_form));
}

void RemoteActorCredentialSharingImpl::OnShareCompleted(
    RequestAgentAuthenticationCallback callback,
    RemoteActorCredentialSharingResult result) {
  actor_config_.reset();
  controller_.reset();
  std::move(callback).Run(result ==
                          RemoteActorCredentialSharingResult::kSuccess);
}

void RemoteActorCredentialSharingImpl::OnSaveCompleted(
    SaveAgentPasswordCallback callback,
    std::string gaia_id,
    RemoteActorCredentialSavingResult result) {
  save_controller_.reset();
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  std::move(callback).Run(ToMojoSaveResult(result, profile, gaia_id));
}

void RemoteActorCredentialSharingImpl::RespondWithError(
    RequestAgentAuthenticationCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), false));
}

void RemoteActorCredentialSharingImpl::RespondWithSaveResult(
    SaveAgentPasswordCallback callback,
    chrome::mojom::SaveAgentPasswordResult result) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), result));
}

}  // namespace password_manager
