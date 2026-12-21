// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_desktop_utils.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_manual_auth_flow.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_sharing_flow.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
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

namespace password_manager {

namespace {

template <typename... Args>
void PostMojoResult(base::OnceCallback<void(Args...)> callback, Args... args) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(args)...));
}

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

// Maps `RemoteActorManualAuthenticationResult` into the coarse-grained public
// Mojo enum so policy, blocklist, visibility, and concurrency rejections are
// not exposed as an oracle to web content.
chrome::mojom::RequestAgentManualAuthenticationResult ToMojoManualAuthResult(
    RemoteActorManualAuthenticationResult result) {
  using MojoResult = chrome::mojom::RequestAgentManualAuthenticationResult;
  switch (result) {
    case RemoteActorManualAuthenticationResult::kSuccess:
      return MojoResult::kSuccess;
    case RemoteActorManualAuthenticationResult::kCancelled:
      return MojoResult::kCancelled;
    case RemoteActorManualAuthenticationResult::kAccountMismatch:
      return MojoResult::kAccountMismatch;
    case RemoteActorManualAuthenticationResult::kUploadFailed:
      return MojoResult::kUploadFailed;
    case RemoteActorManualAuthenticationResult::kOtherError:
    case RemoteActorManualAuthenticationResult::kBlockedByPolicy:
    case RemoteActorManualAuthenticationResult::kRequestAlreadyInProgress:
      return MojoResult::kFailed;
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
  // Explicitly close the receiver before flows are destroyed during member
  // destruction. `weak_ptr_factory_` is declared last so it invalidates before
  // any flow or controller is destroyed, preventing re-entrant callbacks.
  receiver_.reset();
}

void RemoteActorCredentialSharingImpl::Bind(
    mojo::PendingAssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
        receiver) {
  if (receiver_.is_bound()) {
    mojo::ReportBadMessage(
        "RemoteActorCredentialSharing: Receiver is already bound");
    return;
  }
  receiver_.Bind(std::move(receiver));
  receiver_.set_disconnect_handler(
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnReceiverDisconnected,
                     base::Unretained(this)));
}

void RemoteActorCredentialSharingImpl::OnReceiverDisconnected() {
  receiver_.reset();
  // Move flows to locals before resetting so destruction-time cancellation
  // callbacks cannot re-enter `reset()` on member pointers.
  auto sharing_flow = std::move(sharing_flow_);
  sharing_flow.reset();
  if (manual_auth_flow_ && !manual_auth_flow_->HasInFlightSave()) {
    auto manual_auth_flow = std::move(manual_auth_flow_);
    manual_auth_flow.reset();
  }
}

bool RemoteActorCredentialSharingImpl::HasActiveSharingFlow() const {
  return sharing_flow_ && sharing_flow_->IsActive();
}

bool RemoteActorCredentialSharingImpl::HasActiveManualAuth() const {
  return manual_auth_flow_ && manual_auth_flow_->IsActive();
}

void RemoteActorCredentialSharingImpl::RequestAgentAuthentication(
    const std::string& gaia_id,
    const std::string& domain,
    const std::string& task_id,
    chrome::mojom::RequestAgentAuthenticationOptionsPtr options,
    RequestAgentAuthenticationCallback callback) {
  if (!ValidateRequestPreconditions(gaia_id, domain, task_id)) {
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  const std::optional<RemoteActorType> actor_type =
      GetRemoteActorTypeForOrigin(render_frame_host().GetLastCommittedOrigin());
  if (!actor_type.has_value()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kOtherError, std::nullopt);
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  if (HasActiveSharingFlow() || HasActiveManualAuth()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kRequestAlreadyInProgress,
        *actor_type);
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());

  if (!IsAllowedByRemoteActorPolicy(profile, *actor_type)) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kBlockedByPolicy, *actor_type);
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  if (profile->IsOffTheRecord()) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid,
        *actor_type);
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  if (!RemoteActorSharingFlow::HasPasswordManagerClient(render_frame_host())) {
    LogRemoteActorCredentialSharingResult(
        RemoteActorCredentialSharingResult::kOtherError, *actor_type);
    PostMojoResult(std::move(callback), /*success=*/false);
    return;
  }

  sharing_flow_ = std::make_unique<RemoteActorSharingFlow>(render_frame_host(),
                                                           dialog_factory_);
  sharing_flow_->Start(
      *actor_type, gaia_id, domain, task_id,
      options && options->user_has_already_consented,
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnShareCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void RemoteActorCredentialSharingImpl::SaveAgentPassword(
    chrome::mojom::SaveAgentPasswordOptionsPtr options,
    SaveAgentPasswordCallback callback) {
  if (!ValidateSavePreconditions(options)) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  // `ValidateSavePreconditions()` guarantees this request originated from an
  // allowlisted Gemini origin.
  constexpr RemoteActorType kActorType = RemoteActorType::kGemini;

  if (!ConsumeValidUserActivation(
          &features::
              RemoteActorCredentialSharingRequireUserActivationEnabled)) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (profile->IsOffTheRecord()) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  if (!IsAllowedByRemoteActorPolicy(profile, kActorType)) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  if (save_controller_ || HasActiveManualAuth()) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  const std::optional<url::Origin> target_origin =
      GetOriginFromDomainOrOrigin(options->domain);
  if (target_origin && IsUrlDisallowedByPasswordManagerBlocklist(
                           profile, target_origin->GetURL())) {
    PostMojoResult(std::move(callback),
                   chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    return;
  }

  save_controller_ = CreateRemoteActorSavingController(
      profile, GetRemoteActorConfig(kActorType));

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
  using MojoResult = chrome::mojom::RequestAgentManualAuthenticationResult;
  using UmaResult = RemoteActorManualAuthenticationResult;

  const std::optional<RemoteActorType> actor_type =
      ValidateManualAuthenticationPreconditions(options);
  if (!actor_type.has_value() ||
      !ConsumeValidUserActivation(
          &features::
              RemoteActorManualAuthenticationRequireUserActivationEnabled)) {
    PostMojoResult(std::move(callback), MojoResult::kFailed);
    return;
  }

  auto reject_request = [&](UmaResult uma_result) {
    LogRemoteActorManualAuthenticationResult(uma_result, *actor_type);
    PostMojoResult(std::move(callback), ToMojoManualAuthResult(uma_result));
  };

  if (HasActiveSharingFlow() || save_controller_ || HasActiveManualAuth()) {
    reject_request(UmaResult::kRequestAlreadyInProgress);
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  const std::optional<url::Origin> target_origin =
      GetOriginFromDomainOrOrigin(options->domain);
  if (!web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE ||
      !target_origin) {
    reject_request(UmaResult::kOtherError);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (std::optional<UmaResult> error =
          RemoteActorManualAuthFlow::CheckAccessAndPolicy(
              profile, *actor_type, options->gaia_id, *target_origin);
      error.has_value()) {
    reject_request(*error);
    return;
  }

  manual_auth_flow_ = std::make_unique<RemoteActorManualAuthFlow>(
      render_frame_host(), manual_entry_dialog_factory_);
  manual_auth_flow_->Start(
      *actor_type, std::move(options->gaia_id), *target_origin,
      std::move(options->task_id), options->default_save_to_gpm,
      base::BindOnce(
          &RemoteActorCredentialSharingImpl::OnManualAuthenticationCompleted,
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

bool RemoteActorCredentialSharingImpl::ValidateRequestPreconditions(
    const std::string& gaia_id,
    const std::string& domain,
    const std::string& task_id) {
  if (!ValidateMainFrameAndProcessAccess(
          "RemoteActorCredentialSharing: Request from subframe")) {
    return false;
  }

  if (!HasValidUserActivation()) {
    return false;
  }

  if (gaia_id.length() > kMaxRemoteActorIdentifierLength ||
      domain.length() > kMaxRemoteActorIdentifierLength ||
      task_id.length() > kMaxRemoteActorIdentifierLength) {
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

  if (!IsRemoteActorManualAuthenticationEnabledForActor(*actor_type)) {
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

void RemoteActorCredentialSharingImpl::OnShareCompleted(
    RequestAgentAuthenticationCallback callback,
    bool success) {
  sharing_flow_.reset();
  std::move(callback).Run(success);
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

void RemoteActorCredentialSharingImpl::OnManualAuthenticationCompleted(
    RequestAgentManualAuthenticationCallback callback,
    RemoteActorManualAuthenticationResult result) {
  manual_auth_flow_.reset();
  std::move(callback).Run(ToMojoManualAuthResult(result));
}

}  // namespace password_manager
