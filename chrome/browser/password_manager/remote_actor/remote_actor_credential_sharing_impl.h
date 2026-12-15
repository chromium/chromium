// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"

class ChromePasswordManagerClient;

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

class RemoteActorCredentialSavingController;
class RemoteActorSelectionDialogController;

class RemoteActorCredentialSharingImpl
    : public chrome::mojom::RemoteActorCredentialSharing,
      public content::DocumentUserData<RemoteActorCredentialSharingImpl>,
      public RemoteActorCredentialSharingController::Delegate {
 public:
  // Factory callback type used to create the credential selection dialog.
  using DialogFactory = base::RepeatingCallback<
      std::unique_ptr<RemoteActorSelectionDialogController>(
          content::WebContents* web_contents,
          std::vector<std::unique_ptr<PasswordForm>> credentials,
          const std::string& credential_domain,
          base::OnceCallback<void(std::optional<PasswordForm>)> callback)>;
  ~RemoteActorCredentialSharingImpl() override;
  RemoteActorCredentialSharingImpl(const RemoteActorCredentialSharingImpl&) =
      delete;
  RemoteActorCredentialSharingImpl& operator=(
      const RemoteActorCredentialSharingImpl&) = delete;

  static void BindReceiver(
      mojo::PendingAssociatedReceiver<
          chrome::mojom::RemoteActorCredentialSharing> receiver,
      content::RenderFrameHost* rfh);

  void Bind(mojo::PendingAssociatedReceiver<
            chrome::mojom::RemoteActorCredentialSharing> receiver);

  // chrome::mojom::RemoteActorCredentialSharing:
  void RequestAgentAuthentication(
      const std::string& gaia_id,
      const std::string& domain,
      const std::string& task_id,
      chrome::mojom::RequestAgentAuthenticationOptionsPtr options,
      RequestAgentAuthenticationCallback callback) override;
  void SaveAgentPassword(chrome::mojom::SaveAgentPasswordOptionsPtr options,
                         SaveAgentPasswordCallback callback) override;
  void RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptionsPtr options,
      RequestAgentManualAuthenticationCallback callback) override;

 private:
  static DialogFactory CreateDefaultFactory();

  explicit RemoteActorCredentialSharingImpl(
      content::RenderFrameHost* rfh,
      DialogFactory dialog_factory = CreateDefaultFactory());

  friend class content::DocumentUserData<RemoteActorCredentialSharingImpl>;
  DOCUMENT_USER_DATA_KEY_DECL();

  // Validates Mojo request preconditions (e.g., primary main frame, user
  // gesture).
  bool ValidateRequestPreconditions(const std::string& gaia_id,
                                    const std::string& domain,
                                    const std::string& task_id);

  // Verifies that `render_frame_host()` is in the primary main frame (reporting
  // `subframe_bad_message` for genuine subframes) and that the renderer process
  // is allowed to access its committed origin.
  bool ValidateMainFrameAndProcessAccess(std::string_view subframe_bad_message);

  // Validates Mojo preconditions for `SaveAgentPassword()`, reporting a Mojo
  // bad message if a compromised renderer violates IPC invariants.
  bool ValidateSavePreconditions(
      const chrome::mojom::SaveAgentPasswordOptionsPtr& options);

  // Validates Mojo preconditions for `RequestAgentManualAuthentication()`,
  // reporting a Mojo bad message if a compromised renderer violates IPC
  // invariants.
  bool ValidateManualAuthenticationPreconditions(
      const chrome::mojom::RequestAgentManualAuthenticationOptionsPtr& options);

  // Returns true if the request is allowed via transient user activation on
  // `render_frame_host()`, a one-time fallback for a popup with a same-site
  // opener whose navigation was initiated by a user gesture, or because
  // `kRemoteActorCredentialSharingRequireUserActivation` is disabled.
  bool HasValidUserActivation();

  // Consumes transient user activation on `render_frame_host()` or the one-time
  // same-site popup fallback, falling back to checking whether
  // `kRemoteActorCredentialSharingRequireUserActivation` is disabled.
  bool ConsumeValidUserActivation();

  // Returns true (and consumes the one-time fallback) if this document is a
  // popup with a same-site opener whose navigation was initiated by a user
  // gesture.
  bool ConsumePopupUserActivation();

  // Returns the `ChromePasswordManagerClient` for the current `WebContents`,
  // or null if unavailable.
  ChromePasswordManagerClient* GetPasswordManagerClient();

  // RemoteActorCredentialSharingController::Delegate:
  void ShowCredentialSelection(
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const url::Origin& origin,
      base::OnceCallback<void(CredentialOrError)> callback) override;
  void CheckIfReauthBeforeFillingRequired(
      base::OnceCallback<void(bool)> callback) override;
  std::unique_ptr<device_reauth::DeviceAuthenticator> GetDeviceAuthenticator()
      override;

  // Callback triggered when the user selects a credential or cancels the
  // dialog.
  void OnDialogResult(base::OnceCallback<void(CredentialOrError)> callback,
                      std::optional<PasswordForm> selected_form);

  // Callback triggered when the sharing service completes the operation.
  void OnShareCompleted(RequestAgentAuthenticationCallback callback,
                        RemoteActorCredentialSharingResult result);

  // Callback triggered when the saving controller completes the operation.
  void OnSaveCompleted(SaveAgentPasswordCallback callback,
                       std::string gaia_id,
                       RemoteActorCredentialSavingResult result);

  // Asynchronously posts a failure response to the Mojo callback.
  void RespondWithError(RequestAgentAuthenticationCallback callback);

  // Asynchronously posts a save result to the Mojo callback.
  void RespondWithSaveResult(SaveAgentPasswordCallback callback,
                             chrome::mojom::SaveAgentPasswordResult result);

  mojo::AssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
      receiver_;

  DialogFactory dialog_factory_;

  // Tracks whether the one-time popup activation fallback for this document has
  // already been consumed.
  bool popup_activation_consumed_ = false;

  std::optional<RemoteActorConfig> actor_config_;
  std::unique_ptr<RemoteActorCredentialSharingController> controller_;
  std::unique_ptr<RemoteActorCredentialSavingController> save_controller_;
  std::unique_ptr<RemoteActorSelectionDialogController> dialog_controller_;

  base::WeakPtrFactory<RemoteActorCredentialSharingImpl> weak_ptr_factory_{
      this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_
