// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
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
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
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
#include "components/sync/service/sync_service.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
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

std::unique_ptr<RemoteActorManualEntryDialogController>
CreateDefaultManualEntryDialog(
    content::WebContents* web_contents,
    const url::Origin& target_origin,
    std::optional<bool> default_save_to_gpm,
    RemoteActorManualEntryDialogController::OnResultCallback callback) {
  return std::make_unique<RemoteActorManualEntryDialogController>(
      web_contents, target_origin, default_save_to_gpm, std::move(callback));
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
    case RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid:
      switch (CheckRemoteActorIdentityAndVaultState(
          IdentityManagerFactory::GetForProfile(profile),
          SyncServiceFactory::GetForProfile(profile), gaia_id)) {
        case RemoteActorIdentityAndVaultState::kNotSignedIn:
          return chrome::mojom::SaveAgentPasswordResult::kNotSignedIn;
        case RemoteActorIdentityAndVaultState::kVaultLocked:
          return chrome::mojom::SaveAgentPasswordResult::kVaultLocked;
        case RemoteActorIdentityAndVaultState::kProfileMismatch:
        case RemoteActorIdentityAndVaultState::kReady:
          return chrome::mojom::SaveAgentPasswordResult::kSaveFailed;
      }
      NOTREACHED();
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

std::optional<chrome::mojom::RequestAgentManualAuthenticationResult>
CheckManualAuthenticationIdentityState(Profile* profile,
                                       std::string_view gaia_id) {
  CHECK(profile);
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  if (profile->IsOffTheRecord()) {
    return Result::kAccountMismatch;
  }
  switch (CheckRemoteActorIdentityAndVaultState(
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile), gaia_id)) {
    case RemoteActorIdentityAndVaultState::kReady:
    case RemoteActorIdentityAndVaultState::kVaultLocked:
      // A locked sync vault hides "Save to GPM" rather than blocking Passbox
      // upload of user-entered credentials.
      return std::nullopt;
    case RemoteActorIdentityAndVaultState::kNotSignedIn:
    case RemoteActorIdentityAndVaultState::kProfileMismatch:
      return Result::kAccountMismatch;
  }
  NOTREACHED();
}

chrome::mojom::RequestAgentManualAuthenticationResult
ToMojoManualAuthenticationResult(RemoteActorCredentialSavingResult result,
                                 Profile* profile,
                                 std::string_view gaia_id) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  switch (result) {
    case RemoteActorCredentialSavingResult::kSuccess:
      return Result::kSuccess;
    case RemoteActorCredentialSavingResult::kCancelled:
      return Result::kCancelled;
    case RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid:
      if (!profile) {
        return Result::kFailed;
      }
      return CheckManualAuthenticationIdentityState(profile, gaia_id)
          .value_or(Result::kFailed);
    case RemoteActorCredentialSavingResult::kSharingFailed:
    case RemoteActorCredentialSavingResult::kSharingServiceUnavailable:
      return Result::kUploadFailed;
    case RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage:
    case RemoteActorCredentialSavingResult::kOtherError:
    case RemoteActorCredentialSavingResult::kBlockedByPolicy:
    case RemoteActorCredentialSavingResult::kCredentialAlreadyExists:
      // Intentionally collapse policy, blocklist, sync storage, and vault
      // conflicts into `kFailed` so they are not exposed as an oracle.
      return Result::kFailed;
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

std::optional<chrome::mojom::RequestAgentManualAuthenticationResult>
CheckManualAuthAccessAndPolicy(Profile* profile,
                               RemoteActorType actor_type,
                               std::string_view gaia_id,
                               const url::Origin& target_origin) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  // Evaluate general `kFailed` preconditions (profile availability and
  // enterprise actor policy) before OTR/identity `kAccountMismatch` checks so
  // `kAccountMismatch` is not returned when the request is already disallowed.
  if (!profile || !IsAllowedByPolicy(profile, actor_type)) {
    return Result::kFailed;
  }
  if (std::optional<Result> identity_error =
          CheckManualAuthenticationIdentityState(profile, gaia_id);
      identity_error.has_value()) {
    return identity_error;
  }
  // Per-profile `PasswordManagerBlocklist` runs after verifying the matching
  // profile (returning opaque `kFailed`), so mismatched, signed-out, or
  // Incognito requests do not check another profile's blocklist.
  if (IsUrlDisallowedByPasswordManagerBlocklist(profile,
                                                target_origin.GetURL())) {
    return Result::kFailed;
  }
  return std::nullopt;
}

// Returns the active synced password store when password saving is enabled
// (user setting & enterprise policy), the sync vault is unlocked, and the
// store is ready for saving, or `nullptr` otherwise.
PasswordStoreInterface* GetReadySyncedPasswordStoreForProfile(
    Profile* profile,
    std::string_view gaia_id) {
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);
  if (!prefs->GetBoolean(prefs::kCredentialsEnableService)) {
    return nullptr;
  }
  const syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  // Hide "Save to GPM" when the sync vault is locked (trusted vault key or
  // custom passphrase required) while still allowing Passbox upload.
  if (!VerifyRemoteActorUserIdentityAndSyncState(
          IdentityManagerFactory::GetForProfile(profile), sync_service,
          gaia_id)) {
    return nullptr;
  }
  const base::expected<RemoteActorSyncedStore, RemoteActorSyncedStoreError>
      store_or_error = GetRemoteActorSyncedStore(
          sync_service,
          ProfilePasswordStoreFactory::GetForProfile(
              profile, ServiceAccessType::EXPLICIT_ACCESS)
              .get(),
          AccountPasswordStoreFactory::GetForProfile(
              profile, ServiceAccessType::EXPLICIT_ACCESS)
              .get());
  if (!store_or_error.has_value() ||
      !IsRemoteActorStoreReadyForSaving(store_or_error->store, sync_service)) {
    return nullptr;
  }
  return store_or_error->store.get();
}

std::unique_ptr<RemoteActorCredentialSavingController> CreateSavingController(
    Profile* profile,
    const RemoteActorConfig& actor_config) {
  auto controller = std::make_unique<RemoteActorCredentialSavingController>(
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
  controller->SetActorParameters(actor_config.actor_type,
                                 actor_config.oauth_client_id,
                                 actor_config.task_namespace_id);
  return controller;
}

}  // namespace

struct RemoteActorCredentialSharingImpl::ManualAuthRequest {
  RequestAgentManualAuthenticationCallback callback;
  RemoteActorConfig actor_config;
  std::string gaia_id;
  url::Origin target_origin;
  std::string task_id;
};

class RemoteActorCredentialSharingImpl::ManualAuthNeverSavedChecker
    : public PasswordStoreConsumer {
 public:
  using ResultCallback =
      base::OnceCallback<void(const PasswordStoreInterface* queried_store,
                              bool is_never_saved)>;

  ManualAuthNeverSavedChecker(PasswordStoreInterface* store,
                              const url::Origin& target_origin,
                              ResultCallback callback)
      : store_(raw_ref<PasswordStoreInterface>::from_ptr(store)),
        target_url_(target_origin.GetURL()),
        signon_realm_(password_manager_util::GetSignonRealm(target_url_)),
        callback_(std::move(callback)) {
    CHECK(callback_);
  }

  ~ManualAuthNeverSavedChecker() override = default;

  void Start() {
    PasswordFormDigest digest(PasswordForm::Scheme::kHtml, signon_realm_,
                              target_url_);
    store_->GetLogins(digest, weak_ptr_factory_.GetWeakPtr());
  }

 private:
  void OnGetPasswordStoreResultsOrErrorFrom(
      PasswordStoreInterface* store,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          results_or_error) override {
    const bool is_never_saved =
        store != &store_.get() || !results_or_error.has_value() ||
        std::ranges::any_of(*results_or_error,
                            [&](const StoredCredential& login) {
                              return login.signon_realm == signon_realm_ &&
                                     login.blocked_by_user;
                            });
    std::move(callback_).Run(&store_.get(), is_never_saved);
  }

  const raw_ref<PasswordStoreInterface> store_;
  const GURL target_url_;
  const std::string signon_realm_;
  ResultCallback callback_;
  base::WeakPtrFactory<ManualAuthNeverSavedChecker> weak_ptr_factory_{this};
};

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

// static
RemoteActorCredentialSharingImpl::ManualEntryDialogFactory
RemoteActorCredentialSharingImpl::CreateDefaultManualEntryFactory() {
  return base::BindRepeating(&CreateDefaultManualEntryDialog);
}

RemoteActorCredentialSharingImpl::RemoteActorCredentialSharingImpl(
    content::RenderFrameHost* rfh,
    DialogFactory dialog_factory,
    ManualEntryDialogFactory manual_entry_dialog_factory)
    : content::DocumentUserData<RemoteActorCredentialSharingImpl>(rfh),
      receiver_(this),
      dialog_factory_(std::move(dialog_factory)),
      manual_entry_dialog_factory_(std::move(manual_entry_dialog_factory)) {
  CHECK(dialog_factory_);
  CHECK(manual_entry_dialog_factory_);
}

RemoteActorCredentialSharingImpl::~RemoteActorCredentialSharingImpl() {
  // Explicitly close the receiver before controllers are destroyed during
  // member destruction. `weak_ptr_factory_` is declared last so it invalidates
  // before `manual_entry_dialog_controller_` and the other controllers are
  // destroyed, preventing re-entrant callbacks during teardown.
  receiver_.reset();
}

void RemoteActorCredentialSharingImpl::Bind(
    mojo::PendingAssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
        receiver) {
  receiver_.Bind(std::move(receiver));
  receiver_.set_disconnect_handler(
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnReceiverDisconnected,
                     base::Unretained(this)));
}

void RemoteActorCredentialSharingImpl::OnReceiverDisconnected() {
  receiver_.reset();
  manual_auth_never_saved_checker_.reset();
  // Move controllers to locals before resetting so destruction-time
  // cancellation callbacks cannot re-enter `reset()` on member pointers.
  auto manual_entry_dialog = std::move(manual_entry_dialog_controller_);
  auto selection_dialog = std::move(dialog_controller_);
  auto sharing_controller = std::move(controller_);
  actor_config_.reset();
  sharing_controller.reset();
  manual_entry_dialog.reset();
  selection_dialog.reset();
}

bool RemoteActorCredentialSharingImpl::HasActiveManualAuth() const {
  return manual_auth_never_saved_checker_ || manual_entry_dialog_controller_ ||
         manual_entry_save_controller_;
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

  if ((controller_ && controller_->IsActive()) || HasActiveManualAuth()) {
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

  if (!ConsumeValidUserActivation(
          &features::
              RemoteActorCredentialSharingRequireUserActivationEnabled)) {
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

  if (save_controller_ || HasActiveManualAuth()) {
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

  save_controller_ =
      CreateSavingController(profile, GetRemoteActorConfig(kActorType));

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
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;

  const std::optional<RemoteActorType> actor_type =
      ValidateManualAuthenticationPreconditions(options);
  if (!actor_type.has_value() ||
      !ConsumeValidUserActivation(
          &features::
              RemoteActorManualAuthenticationRequireUserActivationEnabled)) {
    RespondWithManualAuthenticationResult(std::move(callback), Result::kFailed);
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  const std::optional<url::Origin> target_origin =
      GetOriginFromDomainOrOrigin(options->domain);
  const bool has_active_flow = (controller_ && controller_->IsActive()) ||
                               save_controller_ || HasActiveManualAuth();
  if (!web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE ||
      has_active_flow || !target_origin) {
    RespondWithManualAuthenticationResult(std::move(callback), Result::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (std::optional<Result> error = CheckManualAuthAccessAndPolicy(
          profile, *actor_type, options->gaia_id, *target_origin);
      error.has_value()) {
    RespondWithManualAuthenticationResult(std::move(callback), *error);
    return;
  }

  ManualAuthRequest request{
      .callback = std::move(callback),
      .actor_config = GetRemoteActorConfig(*actor_type),
      .gaia_id = std::move(options->gaia_id),
      .target_origin = *target_origin,
      .task_id = std::move(options->task_id),
  };
  PasswordStoreInterface* synced_store =
      GetReadySyncedPasswordStoreForProfile(profile, request.gaia_id);
  // Hide the "Save to GPM" toggle completely if password saving is disabled by
  // user setting or enterprise policy, the sync vault is locked, or no ready
  // synced password store is available.
  if (!synced_store) {
    ShowManualAuthenticationDialog(web_contents, std::move(request),
                                   /*initial_save_to_gpm=*/std::nullopt);
    return;
  }

  // Check whether the target origin is on the user's "Never saved" list before
  // showing the dialog so the toggle is hidden (rather than shown OFF) for
  // never-saved sites even when `default_save_to_gpm` is false.
  const bool default_save_to_gpm = options->default_save_to_gpm;
  const url::Origin lookup_origin = request.target_origin;
  manual_auth_never_saved_checker_ =
      std::make_unique<ManualAuthNeverSavedChecker>(
          synced_store, lookup_origin,
          base::BindOnce(
              &RemoteActorCredentialSharingImpl::OnManualAuthNeverSavedChecked,
              weak_ptr_factory_.GetWeakPtr(), std::move(request),
              default_save_to_gpm));
  manual_auth_never_saved_checker_->Start();
}

void RemoteActorCredentialSharingImpl::OnManualAuthNeverSavedChecked(
    ManualAuthRequest request,
    bool default_save_to_gpm,
    const PasswordStoreInterface* queried_store,
    bool is_never_saved) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  manual_auth_never_saved_checker_.reset();

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (!render_frame_host().IsInPrimaryMainFrame() || !web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    std::move(request.callback).Run(Result::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (std::optional<Result> error = CheckManualAuthAccessAndPolicy(
          profile, request.actor_config.actor_type, request.gaia_id,
          request.target_origin);
      error.has_value()) {
    std::move(request.callback).Run(*error);
    return;
  }

  const bool gpm_saving_enabled =
      !is_never_saved && GetReadySyncedPasswordStoreForProfile(
                             profile, request.gaia_id) == queried_store;
  ShowManualAuthenticationDialog(web_contents, std::move(request),
                                 gpm_saving_enabled
                                     ? std::optional<bool>(default_save_to_gpm)
                                     : std::nullopt);
}

void RemoteActorCredentialSharingImpl::ShowManualAuthenticationDialog(
    content::WebContents* web_contents,
    ManualAuthRequest request,
    std::optional<bool> initial_save_to_gpm) {
  CHECK(web_contents);
  const url::Origin target_origin = request.target_origin;
  manual_entry_dialog_controller_ = manual_entry_dialog_factory_.Run(
      web_contents, target_origin, initial_save_to_gpm,
      base::BindOnce(
          &RemoteActorCredentialSharingImpl::OnManualAuthenticationDialogResult,
          weak_ptr_factory_.GetWeakPtr(), std::move(request)));
  manual_entry_dialog_controller_->Show();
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

std::optional<RemoteActorType>
RemoteActorCredentialSharingImpl::ValidateManualAuthenticationPreconditions(
    const chrome::mojom::RequestAgentManualAuthenticationOptionsPtr& options) {
  if (!ValidateMainFrameAndProcessAccess(
          "RemoteActorCredentialSharing: Manual authentication request from "
          "subframe")) {
    return std::nullopt;
  }

  const std::optional<RemoteActorType> actor_type =
      GetRemoteActorTypeForOrigin(render_frame_host().GetLastCommittedOrigin());
  if (!actor_type.has_value()) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Manual authentication request from "
        "disallowed origin");
    return std::nullopt;
  }

  if (!features::RemoteActorManualAuthenticationEnabled()) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Manual authentication feature disabled");
    return std::nullopt;
  }

  CHECK(options);
  if (!AreManualAuthenticationArgumentsValid(options->gaia_id, options->domain,
                                             options->task_id)) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Invalid manual authentication "
        "arguments");
    return std::nullopt;
  }

  return actor_type;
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

bool RemoteActorCredentialSharingImpl::ConsumeValidUserActivation(
    base::FunctionRef<bool()> is_activation_required) {
  // Consume transient activation or the one-time same-site popup fallback
  // first, querying `is_activation_required` only as a fallback so
  // user-activated calls do not activate the field trial prematurely.
  if (render_frame_host().ConsumeTransientUserActivation() ||
      ConsumePopupUserActivation()) {
    return true;
  }
  return !is_activation_required();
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

void RemoteActorCredentialSharingImpl::OnManualAuthenticationDialogResult(
    ManualAuthRequest request,
    RemoteActorManualEntryDialogController::DialogOutcome dialog_result) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  manual_entry_dialog_controller_.reset();

  if (!dialog_result.has_value()) {
    switch (dialog_result.error()) {
      case RemoteActorManualEntryDialogDismissReason::kCancelled:
        std::move(request.callback).Run(Result::kCancelled);
        return;
      case RemoteActorManualEntryDialogDismissReason::kFailedToShow:
        std::move(request.callback).Run(Result::kFailed);
        return;
    }
    NOTREACHED();
  }

  if (!render_frame_host().IsInPrimaryMainFrame() ||
      dialog_result->password.empty() ||
      dialog_result->username.size() >
          kMaxSaveAgentPasswordCredentialFieldLength ||
      dialog_result->password.size() >
          kMaxSaveAgentPasswordCredentialFieldLength) {
    std::move(request.callback).Run(Result::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (std::optional<Result> error = CheckManualAuthAccessAndPolicy(
          profile, request.actor_config.actor_type, request.gaia_id,
          request.target_origin);
      error.has_value()) {
    std::move(request.callback).Run(*error);
    return;
  }

  manual_entry_save_controller_ =
      CreateSavingController(profile, request.actor_config);

  RemoteActorCredentialSavingController::NewCredentialParameters params;
  params.source = RemoteActorCredentialSavingController::
      NewCredentialParameters::Source::kManualAuthentication;
  params.gaia_id = request.gaia_id;
  params.domain_or_origin = request.target_origin.Serialize();
  params.task_id = std::move(request.task_id);
  params.username = std::move(dialog_result->username);
  params.password = std::move(dialog_result->password);
  params.save_to_gpm = dialog_result->save_to_gpm;
  params.save_to_passbox = true;

  manual_entry_save_controller_->Start(
      std::move(params),
      base::BindOnce(&RemoteActorCredentialSharingImpl::
                         OnManualAuthenticationSaveCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(request.callback), std::move(request.gaia_id)));
}

void RemoteActorCredentialSharingImpl::OnManualAuthenticationSaveCompleted(
    RequestAgentManualAuthenticationCallback callback,
    std::string gaia_id,
    RemoteActorCredentialSavingResult result) {
  manual_entry_save_controller_.reset();
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  // TODO(crbug.com/595928810): Record dedicated UMA histograms for manual
  // authentication outcomes and dialog UX events.
  std::move(callback).Run(
      ToMojoManualAuthenticationResult(result, profile, gaia_id));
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

void RemoteActorCredentialSharingImpl::RespondWithManualAuthenticationResult(
    RequestAgentManualAuthenticationCallback callback,
    chrome::mojom::RequestAgentManualAuthenticationResult result) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), result));
}

}  // namespace password_manager
