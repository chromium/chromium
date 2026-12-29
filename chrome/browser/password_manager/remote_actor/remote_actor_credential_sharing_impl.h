// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_manual_auth_flow.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_sharing_flow.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace password_manager {

class RemoteActorCredentialSavingController;

class RemoteActorCredentialSharingImpl
    : public chrome::mojom::RemoteActorCredentialSharing,
      public content::DocumentUserData<RemoteActorCredentialSharingImpl> {
 public:
  // Factory callback type used to create the credential selection dialog.
  using DialogFactory = RemoteActorSharingFlow::DialogFactory;
  // Factory callback type used to create the manual authentication dialog.
  using ManualEntryDialogFactory = RemoteActorManualAuthFlow::DialogFactory;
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

  bool is_bound_for_testing() const { return receiver_.is_bound(); }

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
  explicit RemoteActorCredentialSharingImpl(
      content::RenderFrameHost* rfh,
      DialogFactory dialog_factory =
          RemoteActorSharingFlow::CreateDefaultDialogFactory(),
      ManualEntryDialogFactory manual_entry_dialog_factory =
          RemoteActorManualAuthFlow::CreateDefaultDialogFactory());

  friend class content::DocumentUserData<RemoteActorCredentialSharingImpl>;
  DOCUMENT_USER_DATA_KEY_DECL();

  // Handles renderer disconnect (e.g., renderer crash / Sad Tab) by closing
  // any open modal dialogs and cancelling pending pre-dialog work.
  void OnReceiverDisconnected();

  // Returns true if a sharing flow is currently in flight.
  bool HasActiveSharingFlow() const;

  // Returns true if a manual-authentication flow is currently in flight.
  bool HasActiveManualAuth() const;

  // Returns true if any frame in this WebContents currently has an active
  // sharing or manual-authentication flow.
  bool HasActiveFlowInWebContents() const;

  // Validates Mojo request preconditions (e.g., primary main frame or allowed
  // isolated agent subframe — depends on actor type, currently Search only —
  // user gesture, visibility).
  bool ValidateRequestPreconditions(const std::string& gaia_id,
                                    const std::string& domain,
                                    const std::string& task_id);

  // Verifies that the renderer process is allowed to access
  // `render_frame_host()`'s committed origin.
  bool ValidateProcessAccess();

  // Verifies that `render_frame_host()` is either a top-level, non-guest
  // primary main frame or a direct single-level (`A -> B`) isolated Search
  // subframe (reporting `subframe_bad_message` for disallowed subframes, while
  // returning false gracefully for guest main frames and BFCached or
  // pending-deletion primary main frames and eligible Search subframes) and
  // that the renderer process is allowed to access its committed origin.
  bool ValidateAllowedFrameAndProcessAccess(
      std::string_view subframe_bad_message);

  // Verifies that `render_frame_host()` is a top-level, non-guest primary main
  // frame (reporting `subframe_bad_message` for genuine subframes, while
  // returning false gracefully for guest main frames and BFCached or
  // pending-deletion main frames) and that the renderer process is allowed to
  // access its committed origin.
  bool ValidateMainFrameAndProcessAccess(std::string_view subframe_bad_message);

  // Validates Mojo preconditions for `SaveAgentPassword()`, reporting a Mojo
  // bad message if a compromised renderer violates IPC invariants.
  bool ValidateSavePreconditions(
      const chrome::mojom::SaveAgentPasswordOptionsPtr& options);

  // Validates Mojo preconditions for `RequestAgentManualAuthentication()`
  // (primary main frame or allowed isolated Search subframe, process access,
  // actor flag, and arguments), reporting a Mojo bad message if a compromised
  // renderer violates IPC invariants. Returns the resolved `RemoteActorType` on
  // success, or `std::nullopt` on failure.
  std::optional<RemoteActorType> ValidateManualAuthenticationPreconditions(
      const chrome::mojom::RequestAgentManualAuthenticationOptionsPtr& options);

  // Returns true if the request has valid user activation: for primary main
  // frames, transient user activation on `render_frame_host()`, a one-time
  // fallback for a popup with a same-site opener whose navigation was initiated
  // by a user gesture, or `kRemoteActorCredentialSharingRequireUserActivation`
  // disabled; for subframes, strictly transient user activation (checked
  // without consuming, with no popup fallback or flag bypass).
  bool HasValidUserActivation();

  // Consumes valid user activation: for primary main frames, transient user
  // activation on `render_frame_host()` or the one-time same-site popup
  // fallback, falling back to querying `is_activation_required` only when no
  // activation is present; for subframes, strictly consumes transient user
  // activation (no popup fallback or flag bypass).
  bool ConsumeValidUserActivation(
      base::FunctionRef<bool()> is_activation_required);

  // Returns true (and consumes the one-time fallback) if this document is a
  // popup with a same-site opener whose navigation was initiated by a user
  // gesture.
  bool ConsumePopupUserActivation();

  // Callback triggered when the sharing flow completes the operation.
  void OnShareCompleted(RequestAgentAuthenticationCallback callback,
                        std::string gaia_id,
                        RemoteActorCredentialSharingResult result);

  // Callback triggered when the saving controller completes the operation.
  void OnSaveCompleted(SaveAgentPasswordCallback callback,
                       std::string gaia_id,
                       RemoteActorCredentialSavingResult result);

  // Callback triggered when the manual authentication flow completes.
  void OnManualAuthenticationCompleted(
      RequestAgentManualAuthenticationCallback callback,
      RemoteActorManualAuthenticationResult result);

  mojo::AssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
      receiver_;

  DialogFactory dialog_factory_;
  ManualEntryDialogFactory manual_entry_dialog_factory_;

  // Tracks whether the one-time popup activation fallback for this document has
  // already been consumed.
  bool popup_activation_consumed_ = false;

  std::unique_ptr<RemoteActorSharingFlow> sharing_flow_;
  std::unique_ptr<RemoteActorCredentialSavingController> save_controller_;
  std::unique_ptr<RemoteActorManualAuthFlow> manual_auth_flow_;

  base::WeakPtrFactory<RemoteActorCredentialSharingImpl> weak_ptr_factory_{
      this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_IMPL_H_
