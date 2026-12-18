// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_manual_auth_flow.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/types/expected.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_desktop_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom-shared.h"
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
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

namespace {

std::unique_ptr<RemoteActorManualEntryDialogController>
CreateDefaultManualEntryDialog(
    content::WebContents* web_contents,
    const url::Origin& target_origin,
    std::optional<bool> default_save_to_gpm,
    RemoteActorManualEntryDialogController::OnResultCallback callback) {
  return std::make_unique<RemoteActorManualEntryDialogController>(
      web_contents, target_origin, default_save_to_gpm, std::move(callback));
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

}  // namespace

struct RemoteActorManualAuthFlow::Request {
  ResultCallback callback;
  RemoteActorConfig actor_config;
  std::string gaia_id;
  url::Origin target_origin;
  std::string task_id;
};

class RemoteActorManualAuthFlow::NeverSavedChecker
    : public PasswordStoreConsumer {
 public:
  using ResultCallback =
      base::OnceCallback<void(const PasswordStoreInterface* queried_store,
                              bool is_never_saved)>;

  NeverSavedChecker(PasswordStoreInterface* store,
                    const url::Origin& target_origin,
                    ResultCallback callback)
      : store_(raw_ref<PasswordStoreInterface>::from_ptr(store)),
        target_url_(target_origin.GetURL()),
        signon_realm_(password_manager_util::GetSignonRealm(target_url_)),
        callback_(std::move(callback)) {
    CHECK(callback_);
  }

  ~NeverSavedChecker() override = default;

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
  base::WeakPtrFactory<NeverSavedChecker> weak_ptr_factory_{this};
};

// static
RemoteActorManualAuthFlow::DialogFactory
RemoteActorManualAuthFlow::CreateDefaultDialogFactory() {
  return base::BindRepeating(&CreateDefaultManualEntryDialog);
}

// static
std::optional<chrome::mojom::RequestAgentManualAuthenticationResult>
RemoteActorManualAuthFlow::CheckAccessAndPolicy(
    Profile* profile,
    RemoteActorType actor_type,
    std::string_view gaia_id,
    const url::Origin& target_origin) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  CHECK(!target_origin.opaque());
  // Evaluate general `kFailed` preconditions (profile availability and
  // enterprise actor policy) before OTR/identity `kAccountMismatch` checks so
  // `kAccountMismatch` is not returned when the request is already disallowed.
  if (!profile || !IsAllowedByRemoteActorPolicy(profile, actor_type)) {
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

RemoteActorManualAuthFlow::RemoteActorManualAuthFlow(
    content::RenderFrameHost& render_frame_host,
    DialogFactory dialog_factory)
    : render_frame_host_(render_frame_host),
      dialog_factory_(std::move(dialog_factory)) {
  CHECK(dialog_factory_);
}

RemoteActorManualAuthFlow::~RemoteActorManualAuthFlow() = default;

void RemoteActorManualAuthFlow::Start(RemoteActorType actor_type,
                                      std::string gaia_id,
                                      url::Origin target_origin,
                                      std::string task_id,
                                      bool default_save_to_gpm,
                                      ResultCallback callback) {
  CHECK(!std::exchange(has_started_, true));
  CHECK(callback);

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host_.get());
  CHECK(web_contents);
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  CHECK(profile);

  Request request{
      .callback = std::move(callback),
      .actor_config = GetRemoteActorConfig(actor_type),
      .gaia_id = std::move(gaia_id),
      .target_origin = std::move(target_origin),
      .task_id = std::move(task_id),
  };
  PasswordStoreInterface* synced_store =
      GetReadySyncedPasswordStoreForProfile(profile, request.gaia_id);
  // Hide the "Save to GPM" toggle completely if password saving is disabled by
  // user setting or enterprise policy, the sync vault is locked, or no ready
  // synced password store is available.
  if (!synced_store) {
    ShowDialog(web_contents, std::move(request),
               /*initial_save_to_gpm=*/std::nullopt);
    return;
  }

  // Check whether the target origin is on the user's "Never saved" list before
  // showing the dialog so the toggle is hidden (rather than shown OFF) for
  // never-saved sites even when `default_save_to_gpm` is false.
  const url::Origin lookup_origin = request.target_origin;
  never_saved_checker_ = std::make_unique<NeverSavedChecker>(
      synced_store, lookup_origin,
      base::BindOnce(&RemoteActorManualAuthFlow::OnNeverSavedChecked,
                     weak_ptr_factory_.GetWeakPtr(), std::move(request),
                     default_save_to_gpm));
  never_saved_checker_->Start();
}

bool RemoteActorManualAuthFlow::HasInFlightSave() const {
  return save_controller_ != nullptr;
}

bool RemoteActorManualAuthFlow::IsActive() const {
  return never_saved_checker_ || dialog_controller_ || save_controller_;
}

void RemoteActorManualAuthFlow::OnNeverSavedChecked(
    Request request,
    bool default_save_to_gpm,
    const PasswordStoreInterface* queried_store,
    bool is_never_saved) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  never_saved_checker_.reset();

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host_.get());
  if (!render_frame_host_->IsInPrimaryMainFrame() || !web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    std::move(request.callback).Run(Result::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  if (std::optional<Result> error =
          CheckAccessAndPolicy(profile, request.actor_config.actor_type,
                               request.gaia_id, request.target_origin);
      error.has_value()) {
    std::move(request.callback).Run(*error);
    return;
  }

  const bool gpm_saving_enabled =
      !is_never_saved && GetReadySyncedPasswordStoreForProfile(
                             profile, request.gaia_id) == queried_store;
  ShowDialog(web_contents, std::move(request),
             gpm_saving_enabled ? std::optional<bool>(default_save_to_gpm)
                                : std::nullopt);
}

void RemoteActorManualAuthFlow::ShowDialog(
    content::WebContents* web_contents,
    Request request,
    std::optional<bool> initial_save_to_gpm) {
  CHECK(web_contents);
  const url::Origin target_origin = request.target_origin;
  dialog_controller_ = dialog_factory_.Run(
      web_contents, target_origin, initial_save_to_gpm,
      base::BindOnce(&RemoteActorManualAuthFlow::OnDialogResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(request)));
  dialog_controller_->Show();
}

void RemoteActorManualAuthFlow::OnDialogResult(
    Request request,
    RemoteActorManualEntryDialogController::DialogOutcome dialog_result) {
  using Result = chrome::mojom::RequestAgentManualAuthenticationResult;
  dialog_controller_.reset();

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

  if (!render_frame_host_->IsInPrimaryMainFrame() ||
      dialog_result->password.empty() ||
      dialog_result->username.size() >
          kMaxSaveAgentPasswordCredentialFieldLength ||
      dialog_result->password.size() >
          kMaxSaveAgentPasswordCredentialFieldLength) {
    std::move(request.callback).Run(Result::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  if (std::optional<Result> error =
          CheckAccessAndPolicy(profile, request.actor_config.actor_type,
                               request.gaia_id, request.target_origin);
      error.has_value()) {
    std::move(request.callback).Run(*error);
    return;
  }

  save_controller_ =
      CreateRemoteActorSavingController(profile, request.actor_config);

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

  save_controller_->Start(
      std::move(params),
      base::BindOnce(&RemoteActorManualAuthFlow::OnSaveCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(request.callback), std::move(request.gaia_id)));
}

void RemoteActorManualAuthFlow::OnSaveCompleted(
    ResultCallback callback,
    std::string gaia_id,
    RemoteActorCredentialSavingResult result) {
  save_controller_.reset();
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  // TODO(crbug.com/595928810): Record dedicated UMA histograms for manual
  // authentication outcomes and dialog UX events.
  std::move(callback).Run(
      ToMojoManualAuthenticationResult(result, profile, gaia_id));
}

}  // namespace password_manager
