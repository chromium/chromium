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
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/password_manager_constants.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/page.h"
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

std::optional<RemoteActorManualAuthenticationResult>
CheckManualAuthenticationIdentityState(Profile* profile,
                                       std::string_view gaia_id) {
  CHECK(profile);
  using Result = RemoteActorManualAuthenticationResult;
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

RemoteActorManualAuthenticationResult ToManualAuthResult(
    RemoteActorCredentialSavingResult result,
    Profile* profile,
    std::string_view gaia_id) {
  using Result = RemoteActorManualAuthenticationResult;
  switch (result) {
    case RemoteActorCredentialSavingResult::kSuccess:
      return Result::kSuccess;
    case RemoteActorCredentialSavingResult::kCancelled:
      return Result::kCancelled;
    case RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid:
      if (!profile) {
        return Result::kOtherError;
      }
      return CheckManualAuthenticationIdentityState(profile, gaia_id)
          .value_or(Result::kOtherError);
    case RemoteActorCredentialSavingResult::kSharingFailed:
    case RemoteActorCredentialSavingResult::kSharingServiceUnavailable:
      return Result::kUploadFailed;
    case RemoteActorCredentialSavingResult::kBlockedByPolicy:
      return Result::kBlockedByPolicy;
    case RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage:
    case RemoteActorCredentialSavingResult::kOtherError:
    case RemoteActorCredentialSavingResult::kCredentialAlreadyExists:
      return Result::kOtherError;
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
  bool caller_default_save_to_gpm = false;
  std::optional<bool> initial_save_to_gpm;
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
std::optional<RemoteActorManualAuthenticationResult>
RemoteActorManualAuthFlow::CheckAccessAndPolicy(
    Profile* profile,
    RemoteActorType actor_type,
    std::string_view gaia_id,
    const url::Origin& target_origin) {
  using Result = RemoteActorManualAuthenticationResult;
  CHECK(!target_origin.opaque());
  // Evaluate general preconditions (profile availability and enterprise actor
  // policy) before OTR/identity `kAccountMismatch` checks so `kAccountMismatch`
  // is not returned when the request is already disallowed.
  if (!profile) {
    return Result::kOtherError;
  }
  if (!IsAllowedByRemoteActorPolicy(profile, actor_type)) {
    return Result::kBlockedByPolicy;
  }
  if (std::optional<Result> identity_error =
          CheckManualAuthenticationIdentityState(profile, gaia_id);
      identity_error.has_value()) {
    return identity_error;
  }
  // Per-profile `PasswordManagerBlocklist` runs after verifying the matching
  // profile (mapping to opaque `kFailed` on Mojo), so mismatched, signed-out,
  // or Incognito requests do not check another profile's blocklist.
  if (IsUrlDisallowedByPasswordManagerBlocklist(profile,
                                                target_origin.GetURL())) {
    return Result::kBlockedByPolicy;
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

RemoteActorManualAuthFlow::~RemoteActorManualAuthFlow() {
  if (active_actor_type_.has_value()) {
    LogRemoteActorManualAuthenticationResult(
        RemoteActorManualAuthenticationResult::kCancelled,
        *std::exchange(active_actor_type_, std::nullopt));
  }
}

void RemoteActorManualAuthFlow::Start(RemoteActorType actor_type,
                                      std::string gaia_id,
                                      url::Origin target_origin,
                                      std::string task_id,
                                      bool default_save_to_gpm,
                                      ResultCallback callback) {
  CHECK(!std::exchange(has_started_, true));
  CHECK(callback);
  active_actor_type_ = actor_type;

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
      .caller_default_save_to_gpm = default_save_to_gpm,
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
                     weak_ptr_factory_.GetWeakPtr(), std::move(request)));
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
    const PasswordStoreInterface* queried_store,
    bool is_never_saved) {
  never_saved_checker_.reset();

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host_.get());
  if (!render_frame_host_->IsActive() ||
      !render_frame_host_->GetPage().IsPrimary() || !web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    Finish(std::move(request.callback),
           RemoteActorManualAuthenticationResult::kOtherError);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  if (std::optional<RemoteActorManualAuthenticationResult> error =
          CheckAccessAndPolicy(profile, request.actor_config.actor_type,
                               request.gaia_id, request.target_origin);
      error.has_value()) {
    Finish(std::move(request.callback), *error);
    return;
  }

  const bool gpm_saving_enabled =
      !is_never_saved && GetReadySyncedPasswordStoreForProfile(
                             profile, request.gaia_id) == queried_store;
  std::optional<bool> initial_save_to_gpm;
  if (gpm_saving_enabled) {
    const bool pref_allows_default_on =
        profile->GetPrefs()->GetInteger(
            prefs::kRemoteActorManualAuthSaveToGpmDefault) > 0;
    initial_save_to_gpm =
        request.caller_default_save_to_gpm && pref_allows_default_on;
  }
  ShowDialog(web_contents, std::move(request), initial_save_to_gpm);
}

void RemoteActorManualAuthFlow::ShowDialog(
    content::WebContents* web_contents,
    Request request,
    std::optional<bool> initial_save_to_gpm) {
  CHECK(web_contents);
  request.initial_save_to_gpm = initial_save_to_gpm;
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
  dialog_controller_.reset();

  if (!dialog_result.has_value()) {
    switch (dialog_result.error()) {
      case RemoteActorManualEntryDialogDismissReason::kCancelled:
        Finish(std::move(request.callback),
               RemoteActorManualAuthenticationResult::kCancelled);
        return;
      case RemoteActorManualEntryDialogDismissReason::kFailedToShow:
        Finish(std::move(request.callback),
               RemoteActorManualAuthenticationResult::kOtherError);
        return;
    }
    NOTREACHED();
  }

  if (!render_frame_host_->IsActive() ||
      !render_frame_host_->GetPage().IsPrimary() ||
      dialog_result->password.empty() ||
      dialog_result->username.size() >
          kMaxSaveAgentPasswordCredentialFieldLength ||
      dialog_result->password.size() >
          kMaxSaveAgentPasswordCredentialFieldLength) {
    Finish(std::move(request.callback),
           RemoteActorManualAuthenticationResult::kOtherError);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  if (std::optional<RemoteActorManualAuthenticationResult> error =
          CheckAccessAndPolicy(profile, request.actor_config.actor_type,
                               request.gaia_id, request.target_origin);
      error.has_value()) {
    Finish(std::move(request.callback), *error);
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

  const bool submitted_save_to_gpm = dialog_result->save_to_gpm;
  save_controller_->Start(
      std::move(params),
      base::BindOnce(&RemoteActorManualAuthFlow::OnSaveCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(request.callback), std::move(request.gaia_id),
                     request.caller_default_save_to_gpm,
                     request.initial_save_to_gpm, submitted_save_to_gpm));
}

void RemoteActorManualAuthFlow::OnSaveCompleted(
    ResultCallback callback,
    std::string gaia_id,
    bool caller_default_save_to_gpm,
    std::optional<bool> initial_save_to_gpm,
    bool submitted_save_to_gpm,
    RemoteActorCredentialSavingResult result) {
  save_controller_.reset();
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  const RemoteActorManualAuthenticationResult manual_auth_result =
      ToManualAuthResult(result, profile, gaia_id);
  // Only update the synced default pref when the caller requested default-ON
  // (`caller_default_save_to_gpm`); callers that omit `defaultSaveToGpm` or
  // pass `false` never decrement or reset the pref.
  if (manual_auth_result == RemoteActorManualAuthenticationResult::kSuccess &&
      caller_default_save_to_gpm && initial_save_to_gpm.has_value() &&
      profile) {
    PrefService* prefs = profile->GetPrefs();
    const int current =
        prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault);
    if (submitted_save_to_gpm) {
      if (current < constants::kRemoteActorManualAuthSaveToGpmDefaultValue) {
        prefs->SetInteger(
            prefs::kRemoteActorManualAuthSaveToGpmDefault,
            constants::kRemoteActorManualAuthSaveToGpmDefaultValue);
      }
    } else if (*initial_save_to_gpm && current > 0) {
      prefs->SetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault,
                        current - 1);
    }
  }
  Finish(std::move(callback), manual_auth_result);
}

void RemoteActorManualAuthFlow::Finish(
    ResultCallback callback,
    RemoteActorManualAuthenticationResult result) {
  CHECK(active_actor_type_.has_value());
  LogRemoteActorManualAuthenticationResult(
      result, *std::exchange(active_actor_type_, std::nullopt));
  std::move(callback).Run(result);
}

}  // namespace password_manager
