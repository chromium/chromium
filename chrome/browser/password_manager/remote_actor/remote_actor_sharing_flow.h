// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_SHARING_FLOW_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_SHARING_FLOW_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace device_reauth {
class DeviceAuthenticator;
}  // namespace device_reauth

namespace url {
class Origin;
}  // namespace url

namespace password_manager {

class RemoteActorSelectionDialogController;

// Encapsulates a single Desktop `RequestAgentAuthentication` flow, owning the
// sharing controller, credential selection dialog, and device reauthentication
// delegate hooks. Destroying the flow cancels any in-flight work and closes an
// open selection dialog cleanly.
class RemoteActorSharingFlow
    : public RemoteActorCredentialSharingController::Delegate {
 public:
  // Factory callback type used to create the credential selection dialog.
  using DialogFactory = base::RepeatingCallback<
      std::unique_ptr<RemoteActorSelectionDialogController>(
          content::WebContents* web_contents,
          std::vector<std::unique_ptr<PasswordForm>> credentials,
          const std::string& credential_domain,
          base::OnceCallback<void(std::optional<PasswordForm>)> callback)>;

  static DialogFactory CreateDefaultDialogFactory();
  static bool HasPasswordManagerClient(
      content::RenderFrameHost& render_frame_host);
  static bool IsFrameActivePrimaryAndVisible(
      content::RenderFrameHost& render_frame_host);

  // `render_frame_host` must outlive this instance, and `dialog_factory` must
  // be non-null.
  RemoteActorSharingFlow(content::RenderFrameHost& render_frame_host,
                         DialogFactory dialog_factory);
  RemoteActorSharingFlow(const RemoteActorSharingFlow&) = delete;
  RemoteActorSharingFlow& operator=(const RemoteActorSharingFlow&) = delete;
  ~RemoteActorSharingFlow() override;

  // Starts the sharing flow for `actor_type`. Must be called at most once, and
  // only when `HasPasswordManagerClient(render_frame_host)` is true and the
  // profile is not off-the-record.
  void Start(
      RemoteActorType actor_type,
      std::string_view gaia_id,
      std::string_view domain,
      std::string_view task_id,
      bool user_has_already_consented,
      base::OnceCallback<void(RemoteActorCredentialSharingResult)> callback);

  bool IsActive() const;

 private:
  // RemoteActorCredentialSharingController::Delegate:
  void ShowCredentialSelection(
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const url::Origin& origin,
      base::OnceCallback<void(CredentialOrError)> callback) override;
  void CheckIfReauthBeforeFillingRequired(
      base::OnceCallback<void(bool)> callback) override;
  std::unique_ptr<device_reauth::DeviceAuthenticator> GetDeviceAuthenticator()
      override;

  void OnDialogResult(base::OnceCallback<void(CredentialOrError)> callback,
                      std::optional<PasswordForm> selected_form);
  void OnShareCompleted(
      base::OnceCallback<void(RemoteActorCredentialSharingResult)> callback,
      RemoteActorCredentialSharingResult result);

  const raw_ref<content::RenderFrameHost> render_frame_host_;
  DialogFactory dialog_factory_;
  std::optional<RemoteActorConfig> actor_config_;
  std::unique_ptr<RemoteActorCredentialSharingController> controller_;
  std::unique_ptr<RemoteActorSelectionDialogController> dialog_controller_;

  // Must stay last so `OnDialogResult` is invalidated before
  // `dialog_controller_` is destroyed.
  base::WeakPtrFactory<RemoteActorSharingFlow> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_SHARING_FLOW_H_
