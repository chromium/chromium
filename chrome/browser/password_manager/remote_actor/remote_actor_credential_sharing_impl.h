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
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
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

class PasswordStoreInterface;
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
  // Factory callback type used to create the manual authentication dialog.
  using ManualEntryDialogFactory = base::RepeatingCallback<
      std::unique_ptr<RemoteActorManualEntryDialogController>(
          content::WebContents* web_contents,
          const url::Origin& target_origin,
          std::optional<bool> default_save_to_gpm,
          RemoteActorManualEntryDialogController::OnResultCallback callback)>;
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
  static ManualEntryDialogFactory CreateDefaultManualEntryFactory();

  explicit RemoteActorCredentialSharingImpl(
      content::RenderFrameHost* rfh,
      DialogFactory dialog_factory = CreateDefaultFactory(),
      ManualEntryDialogFactory manual_entry_dialog_factory =
          CreateDefaultManualEntryFactory());

  friend class content::DocumentUserData<RemoteActorCredentialSharingImpl>;
  DOCUMENT_USER_DATA_KEY_DECL();

  // Handles renderer disconnect (e.g., renderer crash / Sad Tab) by closing
  // any open modal dialogs and cancelling pending pre-dialog work.
  void OnReceiverDisconnected();

  // Returns true if a manual-authentication flow is currently in flight.
  bool HasActiveManualAuth() const;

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
  // invariants. Returns the resolved `RemoteActorType` on success, or
  // `std::nullopt` on failure.
  std::optional<RemoteActorType> ValidateManualAuthenticationPreconditions(
      const chrome::mojom::RequestAgentManualAuthenticationOptionsPtr& options);

  // Returns true if the request is allowed via transient user activation on
  // `render_frame_host()`, a one-time fallback for a popup with a same-site
  // opener whose navigation was initiated by a user gesture, or because
  // `kRemoteActorCredentialSharingRequireUserActivation` is disabled.
  bool HasValidUserActivation();

  // Consumes transient user activation on `render_frame_host()` or the one-time
  // same-site popup fallback, falling back to querying
  // `is_activation_required` only when no activation is present.
  bool ConsumeValidUserActivation(
      base::FunctionRef<bool()> is_activation_required);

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

  // In-flight state threaded across async manual-authentication steps.
  struct ManualAuthRequest;

  // Helper to check whether the target origin is on the user's "Never saved"
  // list before showing the manual authentication dialog.
  class ManualAuthNeverSavedChecker;

  // Callback invoked once the pre-dialog "Never saved" lookup completes.
  void OnManualAuthNeverSavedChecked(
      ManualAuthRequest request,
      bool default_save_to_gpm,
      const PasswordStoreInterface* queried_store,
      bool is_never_saved);

  // Shows the browser-process manual authentication dialog attached to
  // `web_contents` with the resolved initial "Save to GPM" toggle state
  // (`std::nullopt` hides the toggle).
  void ShowManualAuthenticationDialog(content::WebContents* web_contents,
                                      ManualAuthRequest request,
                                      std::optional<bool> initial_save_to_gpm);

  // Callback triggered when the manual authentication dialog submits,
  // cancels, or fails to show.
  void OnManualAuthenticationDialogResult(
      ManualAuthRequest request,
      RemoteActorManualEntryDialogController::DialogOutcome dialog_result);

  // Callback triggered when the manual authentication saving controller
  // completes.
  void OnManualAuthenticationSaveCompleted(
      RequestAgentManualAuthenticationCallback callback,
      std::string gaia_id,
      RemoteActorCredentialSavingResult result);

  // Asynchronously posts a failure response to the Mojo callback.
  void RespondWithError(RequestAgentAuthenticationCallback callback);

  // Asynchronously posts a save result to the Mojo callback.
  void RespondWithSaveResult(SaveAgentPasswordCallback callback,
                             chrome::mojom::SaveAgentPasswordResult result);

  // Asynchronously posts a manual authentication result to the Mojo callback.
  void RespondWithManualAuthenticationResult(
      RequestAgentManualAuthenticationCallback callback,
      chrome::mojom::RequestAgentManualAuthenticationResult result);

  mojo::AssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
      receiver_;

  DialogFactory dialog_factory_;
  ManualEntryDialogFactory manual_entry_dialog_factory_;

  // Tracks whether the one-time popup activation fallback for this document has
  // already been consumed.
  bool popup_activation_consumed_ = false;

  std::optional<RemoteActorConfig> actor_config_;
  std::unique_ptr<RemoteActorCredentialSharingController> controller_;
  std::unique_ptr<RemoteActorCredentialSavingController> save_controller_;
  std::unique_ptr<RemoteActorSelectionDialogController> dialog_controller_;
  std::unique_ptr<ManualAuthNeverSavedChecker> manual_auth_never_saved_checker_;
  std::unique_ptr<RemoteActorManualEntryDialogController>
      manual_entry_dialog_controller_;
  std::unique_ptr<RemoteActorCredentialSavingController>
      manual_entry_save_controller_;

  base::WeakPtrFactory<RemoteActorCredentialSharingImpl> weak_ptr_factory_{
      this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_
