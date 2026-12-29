// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_sharing_flow.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/passwords/remote_actor_selection_dialog_controller.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "url/origin.h"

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

ChromePasswordManagerClient* GetPasswordManagerClientForFrame(
    content::RenderFrameHost& render_frame_host) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host);
  return web_contents
             ? ChromePasswordManagerClient::FromWebContents(web_contents)
             : nullptr;
}

}  // namespace

// static
RemoteActorSharingFlow::DialogFactory
RemoteActorSharingFlow::CreateDefaultDialogFactory() {
  return base::BindRepeating(&CreateDefaultDialog);
}

// static
bool RemoteActorSharingFlow::HasPasswordManagerClient(
    content::RenderFrameHost& render_frame_host) {
  return GetPasswordManagerClientForFrame(render_frame_host) != nullptr;
}

// static
bool RemoteActorSharingFlow::IsFrameActivePrimaryAndVisible(
    content::RenderFrameHost& render_frame_host) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host);
  return web_contents && render_frame_host.IsActive() &&
         render_frame_host.GetPage().IsPrimary() &&
         web_contents->GetVisibility() == content::Visibility::VISIBLE;
}

RemoteActorSharingFlow::RemoteActorSharingFlow(
    content::RenderFrameHost& render_frame_host,
    DialogFactory dialog_factory)
    : render_frame_host_(render_frame_host),
      dialog_factory_(std::move(dialog_factory)) {
  CHECK(dialog_factory_);
}

RemoteActorSharingFlow::~RemoteActorSharingFlow() = default;

void RemoteActorSharingFlow::Start(
    RemoteActorType actor_type,
    std::string_view gaia_id,
    std::string_view domain,
    std::string_view task_id,
    bool user_has_already_consented,
    base::OnceCallback<void(RemoteActorCredentialSharingResult)> callback) {
  CHECK(!controller_);
  CHECK(callback);
  CHECK(HasPasswordManagerClient(*render_frame_host_));

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host_->GetBrowserContext());
  CHECK(profile);
  CHECK(!profile->IsOffTheRecord());
  actor_config_ = GetRemoteActorConfig(actor_type);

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
  controller_->SetUserHasAlreadyConsented(user_has_already_consented);
  controller_->Start(
      gaia_id, domain, task_id,
      base::BindOnce(&RemoteActorSharingFlow::OnShareCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

bool RemoteActorSharingFlow::IsActive() const {
  return controller_ && controller_->IsActive();
}

void RemoteActorSharingFlow::ShowCredentialSelection(
    std::vector<std::unique_ptr<PasswordForm>> credentials,
    const url::Origin& origin,
    base::OnceCallback<void(CredentialOrError)> callback) {
  if (!IsFrameActivePrimaryAndVisible(*render_frame_host_)) {
    std::move(callback).Run(
        base::unexpected(RemoteActorCredentialSharingResult::kOtherError));
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host_.get());
  dialog_controller_ = dialog_factory_.Run(
      web_contents, std::move(credentials), origin.Serialize(),
      base::BindOnce(&RemoteActorSharingFlow::OnDialogResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  CHECK(actor_config_.has_value());
  dialog_controller_->SetActorType(actor_config_->actor_type);
  dialog_controller_->SetActorName(actor_config_->display_name);
  dialog_controller_->SetLearnMoreUrl(actor_config_->learn_more_url);
  dialog_controller_->SetActorIconUrl(actor_config_->icon_url);
  dialog_controller_->Show();
}

// `Start()` checks `HasPasswordManagerClient()`, and as `WebContentsUserData`
// the client outlives `render_frame_host_`.
void RemoteActorSharingFlow::CheckIfReauthBeforeFillingRequired(
    base::OnceCallback<void(bool)> callback) {
  ChromePasswordManagerClient& client =
      CHECK_DEREF(GetPasswordManagerClientForFrame(*render_frame_host_));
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
RemoteActorSharingFlow::GetDeviceAuthenticator() {
  return CHECK_DEREF(GetPasswordManagerClientForFrame(*render_frame_host_))
      .GetDeviceAuthenticator();
}

void RemoteActorSharingFlow::OnDialogResult(
    base::OnceCallback<void(CredentialOrError)> callback,
    std::optional<PasswordForm> selected_form) {
  dialog_controller_.reset();
  if (!selected_form) {
    std::move(callback).Run(base::unexpected(
        RemoteActorCredentialSharingResult::kUserCancelledDialog));
    return;
  }
  if (!render_frame_host_->IsActive() ||
      !render_frame_host_->GetPage().IsPrimary()) {
    std::move(callback).Run(
        base::unexpected(RemoteActorCredentialSharingResult::kOtherError));
    return;
  }
  std::move(callback).Run(std::move(*selected_form));
}

void RemoteActorSharingFlow::OnShareCompleted(
    base::OnceCallback<void(RemoteActorCredentialSharingResult)> callback,
    RemoteActorCredentialSharingResult result) {
  actor_config_.reset();
  controller_.reset();
  std::move(callback).Run(result);
}

}  // namespace password_manager
