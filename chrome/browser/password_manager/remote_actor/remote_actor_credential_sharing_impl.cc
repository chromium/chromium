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
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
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

// Maps `RemoteActorCredentialSharingResult` into the coarse-grained public
// Mojo enum. Non-`kSuccess` granular outcomes clamp to `kFailed` unless
// `kRemoteActorCredentialSharingErrorDetails` is enabled and `rfh` is active in
// a primary page; UI-less outcomes (`kNoPassword`, `kAccountMismatch`, and
// `kUploadFailed`) also require a visible `WebContents`.
chrome::mojom::RequestAgentAuthenticationResult ToMojoAuthResult(
    RemoteActorCredentialSharingResult result,
    content::RenderFrameHost& rfh,
    std::string_view gaia_id) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
  if (result == RemoteActorCredentialSharingResult::kSuccess) {
    return MojoResult::kSuccess;
  }

  MojoResult mojo_result = MojoResult::kFailed;
  switch (result) {
    case RemoteActorCredentialSharingResult::kSuccess:
      NOTREACHED();
    case RemoteActorCredentialSharingResult::kUserCancelledDialog:
      mojo_result = MojoResult::kCancelled;
      break;
    case RemoteActorCredentialSharingResult::kNoPasswordsFound:
      mojo_result = MojoResult::kNoPassword;
      break;
    case RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid: {
      Profile* profile = Profile::FromBrowserContext(rfh.GetBrowserContext());
      if (profile->IsOffTheRecord()) {
        mojo_result = MojoResult::kAccountMismatch;
      } else {
        const RemoteActorIdentityAndVaultState state =
            CheckRemoteActorIdentityAndVaultState(
                IdentityManagerFactory::GetForProfile(profile),
                SyncServiceFactory::GetForProfile(profile), gaia_id);
        if (state == RemoteActorIdentityAndVaultState::kNotSignedIn ||
            state == RemoteActorIdentityAndVaultState::kProfileMismatch) {
          mojo_result = MojoResult::kAccountMismatch;
        }
      }
      break;
    }
    case RemoteActorCredentialSharingResult::kSharingFailed:
    case RemoteActorCredentialSharingResult::kSharingServiceUnavailable:
      mojo_result = MojoResult::kUploadFailed;
      break;
    case RemoteActorCredentialSharingResult::kNoSyncOrAccountStorage:
    case RemoteActorCredentialSharingResult::kBlockedByPolicy:
    case RemoteActorCredentialSharingResult::kRequestAlreadyInProgress:
    case RemoteActorCredentialSharingResult::kAuthenticatorFailed:
    case RemoteActorCredentialSharingResult::kOtherError:
      return MojoResult::kFailed;
  }

  if (mojo_result == MojoResult::kFailed || !rfh.IsActive() ||
      !rfh.GetPage().IsPrimary()) {
    return MojoResult::kFailed;
  }
  // `kCancelled` is strictly post-dialog (UI was already shown); all other
  // granular failures also require a visible WebContents to prevent silent
  // background-tab or mid-flight probing.
  if (mojo_result != MojoResult::kCancelled &&
      !RemoteActorSharingFlow::IsFrameActivePrimaryAndVisible(rfh)) {
    return MojoResult::kFailed;
  }
  return features::RemoteActorCredentialSharingErrorDetailsEnabled()
             ? mojo_result
             : MojoResult::kFailed;
}

// Maps `RemoteActorManualAuthenticationResult` into the coarse-grained public
// Mojo enum so policy, blocklist, visibility, and concurrency rejections are
// not exposed as an oracle to web content.
chrome::mojom::RequestAgentAuthenticationResult ToMojoManualAuthResult(
    RemoteActorManualAuthenticationResult result) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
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

// Returns true if `rfh` is a top-level, non-guest primary main frame (not
// embedded in a `<webview>` / Controlled Frame GuestView or outer document).
bool IsAllowedPrimaryMainFrame(content::RenderFrameHost& rfh) {
  return rfh.IsInPrimaryMainFrame() &&
         rfh.GetParentOrOuterDocumentOrEmbedder() == nullptr &&
         !rfh.GetSiteInstance()->GetSecurityPrincipal().IsGuest();
}

// Checks the structural, origin, and process-isolation invariants for a direct
// single-level Search child iframe (`https://search.google.com`) embedded in a
// top-level allowlisted Search embedder document, independent of whether the
// page is currently active or primary.
//
// Only a direct `A -> B` topology (allowlisted Search embedder top-level main
// frame -> `search.google.com` child) is allowed; any deeper nesting (e.g.,
// `A -> A -> B` or `A -> A -> A -> B`) is rejected.
bool HasAllowedSearchSubframeOriginAndIsolation(content::RenderFrameHost& rfh) {
  if (!features::RemoteActorCredentialSharingSearchIframeEnabled()) {
    return false;
  }

  content::RenderFrameHost* parent = rfh.GetParent();
  if (!parent || parent != rfh.GetMainFrame() ||
      parent->GetParentOrOuterDocumentOrEmbedder() != nullptr) {
    return false;
  }

  const url::Origin& origin = rfh.GetLastCommittedOrigin();
  if (!IsAllowedSearchSubframeOriginPair(origin,
                                         parent->GetLastCommittedOrigin())) {
    return false;
  }

  content::SiteInstance* site_instance = rfh.GetSiteInstance();
  if (site_instance == parent->GetSiteInstance()) {
    return false;
  }
  const content::SecurityPrincipal& security_principal =
      site_instance->GetSecurityPrincipal();
  // Reject <webview> / Controlled Frame guests, whose embedders can inject
  // scripts into guest frames. Also mirror
  // `ShouldExposeGoogleAccountsPrivateApi()` by requiring both a dedicated
  // process and a host-level security principal: `RequiresDedicatedProcess()`
  // alone still holds when sharing a site-locked `google.com` process (e.g.,
  // with `www.google.com` or logical-only OAC), while
  // `GetHost() == origin.host()` verifies the host-level principal and
  // `RequiresDedicatedProcess()` rejects non-dedicated/shared processes (e.g.,
  // `--disable-site-isolation-trials`).
  return !security_principal.IsGuest() &&
         site_instance->RequiresDedicatedProcess() &&
         security_principal.GetHost() == origin.host();
}

bool IsAllowedSearchSubframe(content::RenderFrameHost& rfh) {
  if (!rfh.IsActive() || !rfh.IsRenderFrameLive() ||
      !rfh.GetPage().IsPrimary()) {
    return false;
  }
  content::RenderFrameHost* parent = rfh.GetParent();
  if (!parent || !parent->IsInPrimaryMainFrame()) {
    return false;
  }
  return HasAllowedSearchSubframeOriginAndIsolation(rfh);
}
}  // namespace

DOCUMENT_USER_DATA_KEY_IMPL(RemoteActorCredentialSharingImpl);

// static
void RemoteActorCredentialSharingImpl::BindReceiver(
    mojo::PendingAssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
        receiver,
    content::RenderFrameHost* rfh) {
  if (IsAllowedPrimaryMainFrame(*rfh)) {
    if (!IsRemoteActorCredentialSharingAllowedForOrigin(
            rfh->GetLastCommittedOrigin())) {
      rfh->GetProcess()->ShutdownForBadMessage(
          content::RenderProcessHost::CrashReportMode::GENERATE_CRASH_DUMP);
      return;
    }
  } else if (!IsAllowedSearchSubframe(*rfh)) {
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

bool RemoteActorCredentialSharingImpl::HasActiveFlowInWebContents() const {
  if (HasActiveSharingFlow() || HasActiveManualAuth()) {
    return true;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (!web_contents) {
    return false;
  }
  bool has_active_flow = false;
  web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHostWithAction(
      [&has_active_flow](content::RenderFrameHost* rfh) {
        if (!rfh->IsActive() || !rfh->GetPage().IsPrimary()) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        if (auto* impl =
                RemoteActorCredentialSharingImpl::GetForCurrentDocument(rfh);
            impl &&
            (impl->HasActiveSharingFlow() || impl->HasActiveManualAuth())) {
          has_active_flow = true;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return has_active_flow;
}

void RemoteActorCredentialSharingImpl::RequestAgentAuthentication(
    const std::string& gaia_id,
    const std::string& domain,
    const std::string& task_id,
    chrome::mojom::RequestAgentAuthenticationOptionsPtr options,
    RequestAgentAuthenticationCallback callback) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
  using UmaResult = RemoteActorCredentialSharingResult;

  if (!ValidateRequestPreconditions(gaia_id, domain, task_id)) {
    PostMojoResult(std::move(callback), MojoResult::kFailed);
    return;
  }

  const std::optional<RemoteActorType> actor_type =
      GetRemoteActorTypeForOrigin(render_frame_host().GetLastCommittedOrigin());
  if (!actor_type.has_value()) {
    LogRemoteActorCredentialSharingResult(UmaResult::kOtherError, std::nullopt);
    PostMojoResult(std::move(callback), MojoResult::kFailed);
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  auto reject_request = [&](UmaResult uma_result) {
    LogRemoteActorCredentialSharingResult(uma_result, *actor_type);
    PostMojoResult(std::move(callback),
                   ToMojoAuthResult(uma_result, render_frame_host(), gaia_id));
  };

  if (HasActiveFlowInWebContents()) {
    reject_request(UmaResult::kRequestAlreadyInProgress);
    return;
  }

  // Evaluate general `kFailed` preconditions (target-domain/task validation,
  // client availability, and enterprise actor policy) before OTR / identity
  // `kAccountMismatch` checks so `kAccountMismatch` is not returned when the
  // request is already disallowed.
  if (!GetOriginFromDomainOrOrigin(domain) || task_id.empty() ||
      !RemoteActorSharingFlow::HasPasswordManagerClient(render_frame_host())) {
    reject_request(UmaResult::kOtherError);
    return;
  }

  if (!IsAllowedByRemoteActorPolicy(profile, *actor_type)) {
    reject_request(UmaResult::kBlockedByPolicy);
    return;
  }

  // Reject invalid identity/sync state alongside OTR before constructing
  // `sharing_flow_` so back-to-back calls cannot distinguish Incognito from a
  // regular profile via `HasActiveFlowInWebContents()`.
  if (profile->IsOffTheRecord() ||
      !VerifyRemoteActorUserIdentityAndSyncState(
          IdentityManagerFactory::GetForProfile(profile),
          SyncServiceFactory::GetForProfile(profile), gaia_id)) {
    reject_request(UmaResult::kUserIdentityOrSyncStateInvalid);
    return;
  }

  sharing_flow_ = std::make_unique<RemoteActorSharingFlow>(render_frame_host(),
                                                           dialog_factory_);
  sharing_flow_->Start(
      *actor_type, gaia_id, domain, task_id,
      options && options->user_has_already_consented,
      base::BindOnce(&RemoteActorCredentialSharingImpl::OnShareCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback),
                     gaia_id));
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
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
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

  if (HasActiveFlowInWebContents() || save_controller_) {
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
  if (!ValidateAllowedFrameAndProcessAccess(
          "RemoteActorCredentialSharing: Request from subframe")) {
    return false;
  }

  if (gaia_id.length() > kMaxRemoteActorIdentifierLength ||
      domain.length() > kMaxRemoteActorIdentifierLength ||
      task_id.length() > kMaxRemoteActorIdentifierLength) {
    receiver_.ReportBadMessage(
        "RemoteActorCredentialSharing: Argument length limit exceeded");
    return false;
  }

  if (!HasValidUserActivation()) {
    return false;
  }

  if (!render_frame_host().IsInPrimaryMainFrame()) {
    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(&render_frame_host());
    if (!web_contents ||
        web_contents->GetVisibility() != content::Visibility::VISIBLE) {
      return false;
    }
  }

  return true;
}

bool RemoteActorCredentialSharingImpl::ValidateProcessAccess() {
  content::RenderFrameHost& target_frame = render_frame_host();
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

bool RemoteActorCredentialSharingImpl::ValidateAllowedFrameAndProcessAccess(
    std::string_view subframe_bad_message) {
  content::RenderFrameHost& target_frame = render_frame_host();
  if (!IsAllowedPrimaryMainFrame(target_frame) &&
      !IsAllowedSearchSubframe(target_frame)) {
    // Only kill the renderer if the caller is a disallowed subframe (not a
    // `<webview>` / Controlled Frame guest main frame, nor a top-level main
    // frame or eligible Search subframe that raced into BFCache or pending
    // deletion while a legitimate Mojo call was in flight).
    if (target_frame.GetParentOrOuterDocument() &&
        !HasAllowedSearchSubframeOriginAndIsolation(target_frame)) {
      receiver_.ReportBadMessage(subframe_bad_message);
    }
    return false;
  }

  return ValidateProcessAccess();
}

bool RemoteActorCredentialSharingImpl::ValidateMainFrameAndProcessAccess(
    std::string_view subframe_bad_message) {
  content::RenderFrameHost& target_frame = render_frame_host();

  if (!IsAllowedPrimaryMainFrame(target_frame)) {
    // Only kill the renderer if the caller is genuinely a subframe or nested
    // frame; a `<webview>` / Controlled Frame guest main frame or a top-level
    // main frame racing into BFCache or pending deletion returns false without
    // killing the renderer.
    if (target_frame.GetParentOrOuterDocument()) {
      receiver_.ReportBadMessage(subframe_bad_message);
    }
    return false;
  }

  return ValidateProcessAccess();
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
  if (!ValidateAllowedFrameAndProcessAccess(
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
  if (!render_frame_host().IsInPrimaryMainFrame()) {
    // Subframe requests strictly require transient user activation (no popup
    // fallback and no `kRemoteActorCredentialSharingRequireUserActivation`
    // bypass), checked without consuming so callers can chain
    // `requestAgentManualAuthentication()` on the same click.
    return render_frame_host().HasTransientUserActivation();
  }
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
  if (!render_frame_host().IsInPrimaryMainFrame()) {
    // Subframe requests strictly require and consume transient user activation
    // (no popup fallback and no `is_activation_required` bypass).
    return render_frame_host().ConsumeTransientUserActivation();
  }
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
    std::string gaia_id,
    RemoteActorCredentialSharingResult result) {
  sharing_flow_.reset();
  std::move(callback).Run(
      ToMojoAuthResult(result, render_frame_host(), gaia_id));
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
